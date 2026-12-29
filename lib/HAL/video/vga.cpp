#include "vga.h"
#include "glyphs.h"
#include "../../syscalls.h"

#define SEQ  0x3C4   // последовательность
#define GFX  0x3CE   // графический контроллер
#define CRTC 0x3D4   // развёртка
#define ATTR 0x3C0   // цвета
#define MEMORY 0xA0000

static u8 line_bytes, margin;   // байт в строке и отступ слева, 1 байт = 8 точек

// Регистры VGA с номером: записать новое значение, вернуть старое
static u8 swap_reg(u16 port, u8 index, u8 value) {
	outb(port, index);
	u8 old = inb(port + 1);
	outb(port + 1, value);
	return old;
}

static u8 crtc(u8 index) {
	outb(CRTC, index);
	return inb(CRTC + 1);
}

static void attr(u8 index, u8 value) {
	inb(0x3DA);                 // следующая запись - номер регистра
	outb(ATTR, index | 0x20);   // 0x20 = экран не гасить
	outb(ATTR, value);
}

// Каждый бит цвета лежит в своём слое памяти
static void vga_paint(u8 x, u8 y, const u8 *rows, u8 color) {
	u8 ink = color & 0xF, paper = color >> 4;
	volatile u8 *start = (volatile u8*)(MEMORY + y * FONT_H * line_bytes + margin + x);
	u32 flags = irq_save();     // номер слоя общий на всех
	for(u8 layer = 0; layer < 4; layer++) {
		swap_reg(SEQ, 2, 1 << layer);
		for(u8 i = 0; i < FONT_H; i++)
			start[i * line_bytes] = (ink >> layer & 1 ? rows[i] : 0) | (paper >> layer & 1 ? ~rows[i] : 0);
	}
	irq_restore(flags);
}

// Из текстового режима 80x25 в графику с теми же размерами экрана: монитор или матрица
// ноутбука разницы не заметят, частоты не меняются
static bool vga_probe(void) {
	if(!(inb(0x3CC) & 1)) return false;   // монохромная
	u16 height = (crtc(0x12) | (crtc(7) & 0x02) << 7 | (crtc(7) & 0x40) << 3) + 1;
	if(height < TEXT_H || crtc(1) != SCREEN_W - 1) return false;

	outb(SEQ, 1);
	u8 clock = inb(SEQ + 1);
	bool wide = !(clock & 1);             // буквы по 9 точек, экран 720, а не 640
	line_bytes = wide ? 90 : 80;
	margin = (line_bytes - SCREEN_W) / 2;

	swap_reg(SEQ, 0, 1);                  // остановить на время смены
	swap_reg(SEQ, 1, clock | 0x21);       // 8 точек в байте, экран погашен
	swap_reg(SEQ, 0, 3);
	swap_reg(SEQ, 2, 0x0F);               // пишем во все слои
	swap_reg(SEQ, 4, 0x06);               // память подряд

	swap_reg(CRTC, 0x11, crtc(0x11) & 0x7F);   // снять защиту с регистров 0-7
	if(wide) {                            // те же 720 точек, но по 8, а не по 9
		static const u8 horizontal[6] = {0x6B, 0x59, 0x5A, 0x8E, 0x5E, 0x8A};
		for(u8 i = 0; i < 6; i++) swap_reg(CRTC, i, horizontal[i]);
	}
	swap_reg(CRTC, 0x08, 0);
	swap_reg(CRTC, 0x09, crtc(0x09) & 0x60);   // одна строка памяти = одна строка экрана
	swap_reg(CRTC, 0x0C, 0);
	swap_reg(CRTC, 0x0D, 0);
	swap_reg(CRTC, 0x13, line_bytes / 2);
	swap_reg(CRTC, 0x14, 0);
	swap_reg(CRTC, 0x17, 0xE3);

	static const u8 graphics[9] = {0, 0, 0, 0, 0, 0, 0x05, 0x0F, 0xFF};   // окно 64 КБ с 0xA0000
	for(u8 i = 0; i < 9; i++) swap_reg(GFX, i, graphics[i]);

	attr(0x10, 0x01);                     // графика вместо текста
	attr(0x12, 0x0F);
	attr(0x13, 0);

	for(u32 i = 0; i < (u32)line_bytes * height; i++) *(volatile u8*)(MEMORY + i) = 0;
	swap_reg(SEQ, 1, (clock | 1) & ~0x20);
	glyphs_start(vga_paint);
	return true;
}

const video_driver vga_driver = {vga_probe, glyphs_set_ch, glyphs_get_ch,
	glyphs_set_cl, glyphs_get_cl, glyphs_set_cur};
