#include "lib/in-out.h"
#include "lib/keyboard.h"
#include "lib/video.h"
#include "lib/string.h"
#include "lib/fs.h"
#include "lib/command.h"
#include "lib/settings.h"
#include "lib/cxx.h"
#include "lib/thread.h"
#include "lib/debug.h"
#include "lib/syscalls.h"
#include "lib/process.h"
#include "lib/HAL/hal-disk.h"
#include "lib/HAL/hal-video.h"
#include "lib/HAL/hal-boot.h"
#include "lib/HAL/hal-input.h"
#include "lib/HAL/hal-timer.h"
#include "lib/HAL/hal-power.h"
#include "lib/HAL/hal-time.h"

// Символы на стыке с ассемблером (isr.s) - без манглинга имён
extern "C" {
extern void idt_flush(u32);
extern void isr0(void);  extern void isr1(void);  extern void isr2(void);  extern void isr3(void);
extern void isr4(void);  extern void isr5(void);  extern void isr6(void);  extern void isr7(void);
extern void isr8(void);  extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void); extern void isr15(void);
extern void isr16(void); extern void isr17(void); extern void isr18(void); extern void isr19(void);
extern void isr20(void); extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void); extern void isr27(void);
extern void isr28(void); extern void isr29(void); extern void isr30(void); extern void isr31(void);
extern void irq0(); extern void irq1();
}

extern char bss_start_marker;
extern char bss_end_marker;

inline static void clear_bss(void)
{
    char *p = &bss_start_marker;
    while (p < &bss_end_marker)
        *p++ = 0;
}
void execute(u8 termina);
void kmain(u8 term);
void kidle(void);

typedef struct {
    char* cmd;
    char* args;
    int runner;
} command;

typedef struct {
  u32 gs, fs, es, ds;
  u32 edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax; // pusha
  u32 int_no, err_code;
  u32 ip, cs, flags;
} interrupt_frame;

void execute_command(command comm, u8 termina);

char tab_len = 4;
int read_select = 0;
u8 sector_buffer[PART_SIZE];

int core_state = 0;

static void delay(unsigned int ms);
extern void split_command(char* input, char** cmd, char** args);

void Cissue(const char *err) {
    terminals[termin].wsf("\nss\n", "[ISSUE] ", err);
}

void Cpanic(const char *err) __attribute__((noreturn));
void Cpanic(const char *err) {
    cli();
    terminals[termin].VVGA_COLOR = 0x4F;
    clear_screen();
    wsf("sdsss", "                                  Kernel panic\n\n\n"
        "Core state:", core_state, 
        "\nError: ", err, 
        "\npress any key to reboot");
    
    ser_flush_now();   // kidle уже не работает - сбрасываем serial напрямую
    wait_raw();
    power_reboot();
}

void Cpanic_exc(interrupt_frame *frame, const char *err) __attribute__((noreturn));
void Cpanic_exc(interrupt_frame *frame, const char *err) {
	static char panic_buf[256];
	Cpanic(sf(panic_buf, sizeof(panic_buf), "ssdsdsdsdsdsdsdsdsdsdsd", err,
		"\nerr_code=", frame->err_code,
		" ip=", frame->ip,
		" flags=", frame->flags,
		" eax=", frame->eax,
		"\nebx=", frame->ebx,
		" ecx=", frame->ecx,
		" edx=", frame->edx,
		" esi=", frame->esi,
		"\nedi=", frame->edi,
		" ebp=", frame->ebp,
		" esp=", (u32)(&frame->flags + 1)
	));
}

u8 utc = 0; // UTC+4 Tbilisi

static char empty_args_buf[1] = {0};

void split_command(char* input, char** cmd, char** args) {
    *cmd = input;
    *args = empty_args_buf;
    for (int i = 0; input[i]; i++) {
        if (input[i] == ' ') {
            input[i] = '\0';     // разрезаем строку
            *args = &input[i+1]; // аргументы после пробела (если после пробела пусто - тоже валидная пустая строка)
            return;
        }
    }
}

static inline void delay(unsigned int ms) {
    u32 start = millis();
    while(millis() - start < ms) thread_yield();
}

struct idt_entry {
    u16 offset_lo;
    u16 selector;
    u8  zero;
    u8  flags;
    u16 offset_hi;
} __attribute__((packed));
 
struct idt_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));
 
static struct idt_entry idt[256];
struct idt_ptr idtp;
 
static void idt_set(u8 num, u32 handler) {
    idt[num].offset_lo = handler & 0xFFFF;
    idt[num].offset_hi  = (handler >> 16) & 0xFFFF;
    idt[num].selector   = 0x08;   // 32-bit code segment (см. boot.asm)
    idt[num].zero       = 0;
    idt[num].flags      = 0x8E;  // present, ring0, 32-bit interrupt gate
}
 
static const char* exc_name(int n) {
    switch(n) {
        case 0:  return "Divide by zero";
        case 1:  return "Debug";
        case 2:  return "NMI";
        case 3:  return "Breakpoint";
        case 4:  return "Overflow";
        case 5:  return "Bound range exceeded";
        case 6:  return "Invalid opcode";
        case 7:  return "No FPU";
        case 8:  return "Double fault";
        case 9:  return "Coprocessor overrun";
        case 10: return "Invalid TSS";
        case 11: return "Segment not present";
        case 12: return "Stack fault";
        case 13: return "General protection fault";
        case 14: return "Page fault";
        case 16: return "FPU error";
        case 17: return "Alignment check";
        case 18: return "Machine check";
        case 19: return "SIMD error";
        default: return "Unknown exception";
    }
}

constexpr u8 exc_critical(int n) {
    if(n == 1 || n == 3 || n == 4) return 0;
    return 1;
}
 
extern "C" void isr_handler(interrupt_frame *frame) {
    char buf[8];
    int_to_str((int)frame->int_no, buf, sizeof(buf));
 
    char bbuf[64] = {0};
    stradd(bbuf, "Exception ", buf);
 
    char full[96] = {0};
    stradd(full, bbuf, ": ");
    char full2[96] = {0};
    stradd(full2, full, exc_name((int)frame->int_no));
 
    if(frame->int_no == 1) frame->flags &= ~0x100;
    if(exc_critical((int)frame->int_no)) Cpanic_exc(frame, full2);
    else Cissue(full2);
}
 
void idt_init(void) {
    // Сначала всё обнуляем
    asm volatile("cli");
    for (int i = 0; i < 256; i++) idt_set((u8)i, 0);

    // Исключения 0–31
    void (*handlers[32])(void) = {
        isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7,
        isr8, isr9, isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };
    for (int i = 0; i < 32; i++) idt_set((u8)i, (u32)handlers[i]);

    // === Переназначение PIC ===
    // Master: IRQ0–7  → 32–39
    // Slave:  IRQ8–15 → 40–47
    outb(0x20, 0x11);   // ICW1
    outb(0xA0, 0x11);
    outb(0x21, 0x20);   // ICW2: master offset = 32
    outb(0xA1, 0x28);   // ICW2: slave  offset = 40
    outb(0x21, 0x04);   // ICW3
    outb(0xA1, 0x02);
    outb(0x21, 0x01);   // ICW4
    outb(0xA1, 0x01);

    // Пока маскируем всё
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);

    // Ставим обработчик таймера (IRQ0 → вектор 32)
    idt_set(32, (u32)irq0);
    idt_set(33, (u32)irq1);

    outb(0x21, 0xFC);   // 11111100: IRQ0 и IRQ1
    outb(0xA1, 0xFF);

    // ЗАГРУЖАЕМ IDT В ПРОЦЕССОР
    u32 idt_base = (u32)&idt[0];
    u16 idtr[3];
    idtr[0] = 256 * 8 - 1;
    idtr[1] = (u16)(idt_base & 0xFFFF);
    idtr[2] = (u16)((idt_base >> 16) & 0xFFFF);
    idtp.limit = 256 * 8 - 1;
    idtp.base = idt_base;
    asm volatile("lidt %0" : : "m"(idtr));
    asm volatile("sti");
}

extern "C" void irq_handler(interrupt_frame *frame) {
    // 1. Отправляем EOI (End of Interrupt)
    if (frame->int_no >= 40) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);

    if (frame->int_no == 32) timer_irq();
    if (frame->int_no == 33) kbd_irq();
}

void scan_pci(void) {
    for(int bus=0; bus<256; bus++) 
    for(int slot=0; slot<32; slot++) 
    for(int func=0; func<8; func++) {
        u32 vendor = pci_read(bus,slot,func,0);
        if((vendor & 0xFFFF) != 0xFFFF) {
            u32 classreg = pci_read(bus,slot,func,0x08);
            u8 devclass = classreg >> 24;
            u8 subclass = (classreg >> 16) & 0xFF;
            u16 vendor_id = vendor & 0xFFFF;

            wsf("sdsdsdsdsdsd", "\nBUS:", bus,
                                " SLOT:", slot, 
                                " FUNC:", func,
                                " CLASS:", devclass, 
                                " SUB:", subclass, 
                                " VEND:", vendor_id);
            wait_keypress();
        }
    }
}

void execute(u8 termina) {
    terminals[termina].num[terminals[termina].count - 1] = '\0';

    char* cmd;
    char* args;

    split_command(terminals[termina].num, &cmd, &args);
    command comm;
    comm.cmd = cmd;
    comm.args = args;
    comm.runner = 1;
    execute_command(comm, termina);
}

void compile_script(u32 src, u32 dst);
void run_compiled(u32 mark, u8 termina);

#include "commands.inc"
#include "asmcmds.inc"
// f*ck preprocesor

// Байткод: BYTECODE, инструкции, 0xFF. Инструкция - это номер в asmcmds и аргументы по её
// строке формата: числа пишет put_num, строка кончается нулём, прыжок занимает 2 байта
#define BYTECODE 0xFE
#define NO_ARGS  0xFD   // вместо инструкции, которой не хватило аргументов: ошибка, если до неё дойдёт
#define NCOMMANDS (sizeof(asmcmds) / sizeof(asmcmds[0]))

// Переводит в байткод запись, где аргументы остались текстом: номер, "аргументы", 0, ..., 0xFF.
// Первый проход запоминает, где какая инструкция оказалась, второй подставляет эти места в
// прыжки. В исходнике прыжок - это номер инструкции с единицы (by_line), а в .exe старых
// версий - номер байта в такой записи. В out нужно size + 2 байта. Возвращает длину
static u32 pack(u8 *src, u32 size, u8 *out, bool by_line) {
	u16 *moved = new u16[size + 2];
	memset(moved, 0xFF, (size + 2) * 2);   // прыжок мимо инструкции уведёт за конец программы
	u32 len = 0;
	for(u8 pass = 0; pass < 2; pass++) {
		u32 i = 0, line = 1;
		len = 0;
		out[len++] = BYTECODE;
		while(i < size && src[i] != 0xFF) {
			moved[by_line ? line++ : i] = len;
			u8 command = src[i++];
			cmd_args args = get_args((char*)&src[i]);
			i += strlen((char*)&src[i]) + 1;
			const char *format = command < NCOMMANDS ? asmcmds[command].format : "";
			if(args.amount < strlen(format)) {
				out[len++] = NO_ARGS;
				continue;
			}
			out[len++] = command;
			for(u8 n = 0; format[n]; n++) {
				char *arg = get_arg(args, n);
				if(format[n] == 'n') len += put_num(&out[len], arg);
				else if(format[n] == 's') {
					memcpy(&out[len], arg, strlen(arg) + 1);
					len += strlen(arg) + 1;
				} else {
					u32 target = str_to_int(arg);
					u16 to = target < size + 2 ? moved[target] : 0xFFFF;
					memcpy(&out[len], &to, 2);
					len += 2;
				}
			}
		}
		moved[by_line ? line : i] = len;
		out[len++] = 0xFF;
	}
	delete[] moved;
	return len;
}

void compile_script(u32 src, u32 dst) {
	static u8 text[MAX_PARTS * PART_SIZE + 1];
	static u8 code[sizeof(text) + 2];
	u8 part[PART_SIZE];
	char row[128];
	u32 row_len = 0, size = 0, strings = 0;

	u32 parts = count_sectors(src);
	if(parts > MAX_PARTS) parts = MAX_PARTS;
	u32 total = parts * PART_SIZE;

	for(u32 i = 0; i <= total; i++) {
		if(i < total && !(i % PART_SIZE)) {
			memset(part, 0, PART_SIZE);
			readFilePart(src, i / PART_SIZE, part);
		}
		char c = i < total ? part[i % PART_SIZE] : '\n';   // последняя строка может быть без \n
		if(!c || (u8)c == 0xFF || (i == total && !row_len)) continue;
		if(c != '\n') {
			if(row_len < sizeof(row) - 1) row[row_len++] = c;
			continue;
		}
		row[row_len] = '\0';
		row_len = 0;
		strings++;
		char *cmd, *args;
		split_command(row, &cmd, &args);

		u32 command = 0;
		while(command < NCOMMANDS && strcmp(cmd, asmcmds[command].name)) command++;
		if(command == NCOMMANDS) {
			wsf("ss", "\nCompilation error: invalid command: ", cmd);
			return;
		}
		u32 len = strlen(args) + 1;
		if(size + 1 + len + 1 > MAX_PARTS * PART_SIZE) {
			wsf("s", "\nCompilation error: output buffer full");
			return;
		}
		text[size++] = command;
		memcpy(&text[size], args, len);
		size += len;
	}
	text[size] = 0xFF;

	u32 len = pack(text, size, code, true);
	memset(&code[len], 0, sizeof(code) - len);
	for(u32 k = 0; k * PART_SIZE < len; k++) setFile(dst, k, &code[k * PART_SIZE]);
	wsf("sd", "\nCompilation finished in string ", strings);
}

void run_compiled(u32 mark, u8 termina) {
	u32 parts = count_sectors(mark);
	if(parts > MAX_PARTS) parts = MAX_PARTS;
	u32 size = parts * PART_SIZE;
	u8 *code = new u8[size + 8];
	memset(code, 0xFF, size);              // непрочитанный хвост = конец байткода
	memset(&code[size], 0, 8);
	for(u32 p = 0; p < parts; p++) readFilePart(mark, p, &code[p * PART_SIZE]);

	if(code[0] != BYTECODE) {              // собрана старой версией
		u8 *packed = new u8[size + 8];
		size = pack(code, size, packed, false);
		delete[] code;
		code = packed;
	}

	u8 *memory = nullptr;
	u16 mem_size = 0;
	u32 ip = 1;

	while(ip < size && code[ip] != 0xFF) {
		u8 command = code[ip++];
		if(command >= NCOMMANDS) {
			if(command == NO_ARGS) terminals[termina].write_string("\nProgram finished with runtime error. Insufficient arguments");
			else terminals[termina].wsf("sd", "\nProgram finished with runtime error. Invalid command index: ", (int)command);
			break;
		}

		asm_args args;
		u8 n = 0;
		for(const char *format = asmcmds[command].format; *format; format++) {
			if(*format == 'n') args.num[n++] = get_num(code, &ip, memory, mem_size);
			else if(*format == 's') {
				args.str = (char*)&code[ip];
				ip += strlen(args.str) + 1;
			} else {
				args.num[n++] = code[ip] | code[ip + 1] << 8;
				ip += 2;
			}
		}

		cmd_ret r = asmcmds[command].func_ptr(args, termina, &memory, &mem_size, &ip);
		if(r.errorcode) {
			terminals[termina].wsf("sdssss", "\nProgram exited with exit code ", r.errorcode, ". Error: ", r.error, ". Command: ", asmcmds[command].name);
			break;
		}
		// Команда могла изменить ip - проверяем, что прыжок остался внутри программы
		if(ip > size) {
			terminals[termina].wsf("ss", "\nProgram finished with runtime error. Jump out of range. Command: ", asmcmds[command].name);
			break;
		}
	}
	delete[] memory;
	delete[] code;
}

void execute_command(command comm, u8 termina) {
    int i = 0;
    u8 found = 0;
    for(; (u64)i < sizeof(commands) / sizeof(run_cmd); i++) if(strcmp(commands[i].name, comm.cmd) == 0) {
        cmd_args a = get_args(comm.args);
        cmd_ret r = commands[i].func_ptr(a, termina);
        if(r.errorcode) terminals[termina].wsf("\ncdcs", '[', r.errorcode, ']', r.error);
        found = 1;
        break;
    }

    if (!found) {
        char cmd[256] = {0}; 
        stradd(cmd, terminals[termina].path, comm.cmd);
        stradd(cmd, cmd, ".exe");
        u32 f = findFile(cmd);
        if(f) {
            run_compiled(f, termina);
        } else {
            terminals[termina].put_char(newline);
            terminals[termina].write_string("incorrect command");
        }
    }

    terminals[termina].count = 0;
    for(int j = 0; j < CMD_BUFFER_SIZE; j++) terminals[termina].num[j] = 0;
}

void kinit(void) {
    timer_init();
    video_init();
    clear_screen();
    init_terminals();
    terminals[termin].VVGA_COLOR = 0x0F;
    if(input_init()) Cpanic("No keyboard");
    core_state++;
    if(disk_init()) Cissue("Cannot init disk");
    core_state++;
    u64 checksum = 0;
    for(int i = 1; i < 299; i++) {
        u8 a[512];
        disk_read_lba(i, a);
        for(int k = 0; k < 512; k++) checksum += a[k];
        checksum = checksum % 512;
    }
    core_state++;
    init_fs(); 
    asm volatile("sti");
    if(!inited) {
        write_string("MAT not formatted, format? (y/n)");
        char choi = choice("nyNY");
        if(choi == 'y' || choi == 'Y') {
            char name[17];
            write_string("\ndrive label:");
            format(get_string(name, NO_TERM, 16, 0b101));
            clear_screen();
            u32 m = createFile("/krnl/checksum");
            u8 a[PART_SIZE] = {};
            int_to_str(checksum, (char *)a, PART_SIZE);
            setFile(m, 0, a);
        }
    } else {
        u8 a[PART_SIZE] = {0};
        if (!readFilePart(findFile("/krnl/checksum"), 0, a)) {
            u32 m = createFile("/krnl/checksum");
            int_to_str(checksum, (char *)a, PART_SIZE);
            setFile(m, 0, a);
        }
        u16 cheksum = str_to_int((const char *) a);
        if (cheksum != checksum) Cpanic("Incorrect kernel checksum");
    }
    core_state++;
    s16 t_utc = settings_read(0);
    if(t_utc != -1) utc = t_utc;
    else settings_create();
    if(ser_init()) Cissue("No serial or parallel port, debug is off");
    core_state++;
    write_string("greenOS bootloader\npress any key to boot");
    core_state++;
    wait_keypress();
    clear_screen();
    terminals[termin].VVGA_COLOR = 0x02;
    for(u8 i = 0; i < (sizeof(terminals) / sizeof(terminal)); i++) {
        static char c[15]; // С запасом на разширение
        process_create(sf(c, 15, "sd", "Terminal ", i), kmain, i);
    }
    ser_putc('i');
    timer_on_tick(thread_tick);
    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);
    outb(0x20, 0x20);
    ser_putc('j');
    core_state++;
}

void kmain(u8 term) {
    ser_putc('k');
    char temp[64] = {0};
    ser_puts(sf(temp, 64, "sdsd", "term:", term, "findFile", findFile("/startup.exe")));
    if(!term && findFile("/startup.exe")) run_compiled(findFile("/startup.exe"), 0);
    terminals[term].write_string("greenOS\n>");
    automs = 1;
    for (;;) {
        if(termin != term) {
            thread_yield();
            continue; //thread_yield ыглядит нерабочим
        }
        char c = read_key(1, term);
        if (c == '\b') {
            if (terminals[term].count > 0) {
                terminals[term].count--;
                terminals[term].num[terminals[term].count] = 0;
                terminals[term].del_symbol();
            }
            continue;
        }
        terminals[term].num[terminals[term].count] = c;
        terminals[term].count++;
        if (c == 9) {
            terminals[term].count--;
            for (int i = 0; i < tab_len; i++) {
                terminals[term].num[terminals[term].count] = ' ';
                terminals[term].count++;
                terminals[term].put_char(' ');
            }
            continue;
        }
        if (c == 10) execute(term);
        if (c != 8 && c != 9) terminals[term].put_char(c);
        if (c == 10) terminals[term].put_char('>');
    }
}

void kidle(void) {
    while(true) {
        ser_flush(0);
        syscalls_run();

        // idle
        thread_yield();
        asm volatile("hlt");
    }
}

extern "C" __attribute__((section(".text.start")))
void _start(void) {
    clear_bss();
    boot_init();
    idt_init();
    asm volatile(
        ".intel_syntax noprefix\n"
        "mov eax, cr0\n"
        "and eax, ~(1 << 2)\n"
        "and eax, ~(1 << 3)\n"
        "mov cr0, eax\n"
        "fninit\n"
        ".att_syntax prefix\n"
        ::: "eax"
    );
    cxx_init();
    kinit();
    kidle();
    ser_putc('S');
    Cpanic("Kernel process stopped working");
    for (;;) {
        asm volatile("cli; hlt");
    }
}