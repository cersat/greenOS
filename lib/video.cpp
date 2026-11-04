#include "in-out.h"
#include "video.h"
#include "string.h"

u8 automs = 0;
u8 termin = 0;
static volatile u8* const VGA = (volatile u8*)0xB8000;

u8 VGA_COLOR = 0x2;

static inline void ser_putc(char c){
	while(!(inb(0x3F9-1+5) & 0x20));
	outb(0x3F8, (u8)c);
}
static u8 ser_ready = 0;

void terminal::move_cursor() {
	if (number != termin) return;
	outb(0x3D4, 0x0F);
	outb(0x3D5, (u8)(ccursor & 0xFF));
	outb(0x3D4, 0x0E);
	outb(0x3D5, (u8)((ccursor >> 8) & 0xFF));
}

void terminal::del_symbol(void) {
	if (ccursor > 0) {
		ccursor--;
		FAKEVGA[ccursor * 2] = ' ';
		FAKEVGA[ccursor * 2 + 1] = VGA_COLOR;
		if (number == termin) {
			VGA[ccursor * 2] = ' ';
			VGA[ccursor * 2 + 1] = VGA_COLOR;
		}
		move_cursor();
	}
}

void terminal::clear_screen(void) {
	for (u16 i = 0; i < VGA_WIDTH * VGA_HEIGHT; ++i) {
		FAKEVGA[i * 2] = ' ';
		FAKEVGA[i * 2 + 1] = VGA_COLOR;
	}
	if (number == termin) {
		for (u16 i = 0; i < VGA_WIDTH * VGA_HEIGHT; ++i) {
			VGA[i * 2] = ' ';
			VGA[i * 2 + 1] = VGA_COLOR;
		}
	}
	ccursor = 0;
	move_cursor();
}

void terminal::set_char(u8 x, u8 y, char c) {
	u16 pos = y * VGA_WIDTH + x;
	FAKEVGA[pos * 2] = (u8)c;
	FAKEVGA[pos * 2 + 1] = VVGA_COLOR;
	if (number == termin) {
		VGA[pos * 2] = (u8)c;
		VGA[pos * 2 + 1] = VVGA_COLOR;
	}
}

void terminal::set_color(u8 x, u8 y, char c) {
	u16 pos = y * VGA_WIDTH + x;
	FAKEVGA[pos * 2 + 1] = (u8)c;
	if (number == termin) {
		VGA[pos * 2 + 1] = (u8)c;
	}
}

char terminal::get_char(u8 x, u8 y) {
	u16 pos = y * VGA_WIDTH + x;
	return (char)FAKEVGA[pos * 2];
}

char terminal::get_color(u8 x, u8 y) {
	u16 pos = y * VGA_WIDTH + x;
	return (char)FAKEVGA[(pos * 2) + 1];
}

void terminal::move_screen() {
	// 1. Сдвигаем все строки (начиная со второй, j = 1) на одну строку вверх
	for (u8 j = 1; j < VGA_HEIGHT; j++) {
		for (u8 i = 0; i < VGA_WIDTH; i++) {
			// Копируем символ из текущей строки j в строку выше (j - 1)
			int color = get_color(i, j);
			set_char(i, j - 1, get_char(i, j));
			set_color(i, j - 1, color);
		}
	}

	// 2. Очищаем самую нижнюю строку, чтобы она не дублировалась
	for (u8 i = 0; i < VGA_WIDTH; i++) {
		set_char(i, VGA_HEIGHT - 1, ' '); // Записываем пробел (или 0)
	}
}

// Переносит сохранённый экран терминала (FAKEVGA) целиком в buf - используется
// при переключении активного терминала (termin), чтобы отрисовать его на
// реальном экране. На горячем пути (put_char и т.п.) не используется -
// там пишем сразу в нужный байт VGA, без копирования всех 4000 байт.
void terminal::copy_screen(char *buf) {
	memcpy(buf, FAKEVGA, VGA_SIZE);
}

void terminal::paste_screen(char *buf) {
	memcpy(FAKEVGA, buf, VGA_SIZE);
}

void terminal::put_char_color(char c, int color) {
	int col = VGA_COLOR;
	VGA_COLOR = color;
	put_char(c);
	VGA_COLOR = col;
}

void terminal::put_char(char c) {
	if(!ser_ready){
		outb(0x3F8+1,0x00); outb(0x3F8+3,0x80); outb(0x3F8+0,0x03);
		outb(0x3F8+1,0x00); outb(0x3F8+3,0x03); outb(0x3F8+2,0xC7); outb(0x3F8+4,0x0B);
		ser_ready = 1;
	}
	ser_putc(c);

	if (c == '\n') {
		ccursor += (VGA_WIDTH - (ccursor % VGA_WIDTH));
	} else {
		FAKEVGA[ccursor * 2] = (u8)c;
		FAKEVGA[ccursor * 2 + 1] = VGA_COLOR;
		if (number == termin) {
			VGA[ccursor * 2] = (u8)c;
			VGA[ccursor * 2 + 1] = VGA_COLOR;
		}
		++ccursor;
	}

	// единая точка проверки переполнения - после ЛЮБОГО символа, не только '\n'
	if (ccursor >= VGA_WIDTH * VGA_HEIGHT) {
		if (automs) {
			move_screen();
			ccursor -= VGA_WIDTH;
		} else {
			ccursor = 0;
		}
	}

	move_cursor();
}

void terminal::print_dec(u32 value) {
	int i = 2;
	if(value >= 10) i = 3;
	if(value >= 100) i = 4;
	if(value >= 1000) i = 5;
	if(value >= 10000) i = 6;
	char buffer[i];

	buffer[i - 1] = 0;
	write_string(int_to_str(value, buffer, sizeof(buffer)));
}

void terminal::print_hex(u32 value) {
	char hex_chars[] = "0123456789ABCDEF";
	char buffer[9];

	buffer[8] = 0;

	for(int i = 7; i >= 0; i--) {
		buffer[i] = hex_chars[value & 0xF];
		value >>= 4;
	}

	write_string(buffer);
}

void terminal::print_bin(u32 value) {
	for(int i = 31; i >= 0; i--) {
		u32 bit = (value >> i) & 1;
		put_char(bit + '0');
	}
}

void terminal::print_bit(u32 value, u8 bits) {
	for(int i = bits - 1; i >= 0; i--) {
		u32 bit = (value >> i) & 1;
		put_char(bit + '0');
	}
}

void terminal::write_string(const char* s) {
	while (*s) {
		put_char(*s++);
	}
}

void terminal::write_string_point(const char* s, int *x, int y) {
	while (*s) {
		set_char(*x++, y, *s++);
	}
}

void terminal::vwsf_point(int x, int y, const char *fmt, va_list args) {
	while (*fmt) {
		switch (*fmt) {
			case 's': {
				char *s = va_arg(args, char*);
				write_string_point(s, &x, y);
				break;
			}
			case 'd': {
				int v = va_arg(args, int);
				char buf[12];
				write_string_point(int_to_str(v, buf, sizeof(buf)), &x, y);
				break;
			}
			case 'x': {
				u32 v = va_arg(args, u32);
				char buf[9];
				write_string_point(hex_to_str(v, buf, sizeof(buf)), &x, y);
				break;
			}
			case 'b': {
				u32 v = va_arg(args, u32);
				char buf[33];
				write_string_point(bin_to_str(buf, v), &x, y);
				break;
			}
			case 'c': {
				char c = (char)va_arg(args, int);
				set_char(x++, y, c);
				break;
			}
			case ' ': {
				set_char(x++, y, ' ');
				break;
			}
			case '\n': {
				set_char(x++, y, '\n');
				break;
			}
			default: {
				break;
			}
		}
		fmt++;
	}
}

void terminal::wsf_point(int x, int y, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	vwsf_point(x, y, fmt, args);
	va_end(args);
}

void terminal::vwsf(const char *fmt, va_list args) {
	while (*fmt) {
		switch (*fmt) {
			case 's': {
				char *s = va_arg(args, char*);
				write_string(s);
				break;
			}
			case 'd': {
				int v = va_arg(args, int);
				char buf[12];
				write_string(int_to_str(v, buf, sizeof(buf)));
				break;
			}
			case 'x': {
				u32 v = va_arg(args, u32);
				char buf[9];
				write_string(hex_to_str(v, buf, sizeof(buf)));
				break;
			}
			case 'b': {
				u32 v = va_arg(args, u32);
				print_bin(v);
				break;
			}
			case 'c': {
				char c = (char)va_arg(args, int);
				put_char(c);
				break;
			}
			case ' ': {
				put_char(' ');
				break;
			}
			case '\n': {
				put_char('\n');
				break;
			}
			default: {
				break;
			}
		}
		fmt++;
	}
}

void terminal::wsf(const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	vwsf(fmt, args);
	va_end(args);
}

constexpr u8 terminals_amount = 10;
terminal terminals[terminals_amount];

void init_terminals(void) {
    for(u8 i = 0; i < terminals_amount; i++) terminals[i].number = i;
}

void move_cursor(void) {
    terminals[termin].move_cursor();
}

void del_symbol(void) {
    terminals[termin].del_symbol();
}

void clear_screen(void) {
    terminals[termin].clear_screen();
}


void set_char(u8 x, u8 y, char c) {
    terminals[termin].set_char(x, y, c);
}

void set_color(u8 x, u8 y, char c) {
    terminals[termin].set_color(x, y, c);
}

char get_char(u8 x, u8 y) {
    return terminals[termin].get_char(x, y);
}

char get_color(u8 x, u8 y) {
    return terminals[termin].get_color(x, y);
}

void move_screen() {
    terminals[termin].move_screen();
}

void put_char_color(char c, int color) {
    terminals[termin].put_char_color(c, color);
}

void put_char(char c) {
    terminals[termin].put_char(c);
}

void print_dec(u32 value) {
    terminals[termin].print_dec(value);
}

void print_hex(u32 value) {
    terminals[termin].print_hex(value);
}

void print_bin(u32 value) {
    terminals[termin].print_bin(value);
}

void print_bit(u32 value, u8 bits) {
    terminals[termin].print_bit(value, bits);
}

void write_string(const char* s) {
    terminals[termin].write_string(s);
}

void write_string_point(const char* s, int *x, int y) {
    terminals[termin].write_string_point(s, x, y);
}

void wsf_point(int x, int y, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	terminals[termin].vwsf_point(x, y, fmt, args);
	va_end(args);
}

void wsf(const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	terminals[termin].vwsf(fmt, args);
	va_end(args);
}