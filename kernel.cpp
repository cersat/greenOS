#include "lib/in-out.h"
#include "lib/keyboard.h"
#include "lib/video.h"
#include "lib/disk.h"
#include "lib/string.h"
#include "lib/fs.h"
#include "lib/command.h"
#include "lib/settings.h"
#include "lib/cxx.h"
#include "lib/thread.h"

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
extern void irq0();
}

extern char bss_start_marker;
extern char bss_end_marker;

static void clear_bss(void)
{
    char *p = &bss_start_marker;
    while (p < &bss_end_marker)
        *p++ = 0;
}
void execute(void);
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

void execute_command(command comm);

char tab_len = 4;
int read_select = 0;
u8 sector_buffer[PART_SIZE];

int core_state = 0;

static void delay(unsigned int ms);
extern void split_command(char* input, char** cmd, char** args);

void Cpanic(const char *err) __attribute__((noreturn));
void Cpanic(const char *err) {
    VGA_COLOR = 0x4F;
    clear_screen();
    wsf("ssdss", "                                     Kernel panic\n\n\n"
        "Core state:", core_state, 
        "\nError: ", err, 
        "\npress any key to reboot");
    wait_keypress();
    outb(0x64, 0xFE);
    while(1);
}

void rtc_wait() {
    outb(0x70, 0x0A);
    u8 val = inb(0x71);
    while(val & 0x80) {
        outb(0x70, 0x0A);
        val = inb(0x71);
    }
}

u8 utc = 0; // UTC+4 Tbilisi

u8 rtc_read(u8 reg) {
    outb(0x70, 0x0B);
    u8 regB = inb(0x71);

    outb(0x70, reg);
    u8 val = inb(0x71);

    if (regB & 0x04) {
        return val;               // уже бинарный формат — возвращаем как есть
    } else {
        return (val & 0x0F) + ((val >> 4) * 10);  // BCD -> обычное число
    }
}

void run_script(u32 sector) {
    static u8 script_buffer[MAX_PARTS * PART_SIZE];
    memset(script_buffer, 0, MAX_PARTS * PART_SIZE);

    u32 parts = count_sectors(sector);
    if (parts > MAX_PARTS) parts = MAX_PARTS;
    u32 total_bytes = parts * PART_SIZE;

    char rnum[128];
    int rcount = 0;// счетчик символов в rnum
    int i = 0;
    u16 strings = 0;
    for (; (u32)i < total_bytes; i++) {
        if(!(i % PART_SIZE)) readFilePart(sector, i / PART_SIZE, &script_buffer[i]);
        char c = script_buffer[i];

        // Пропускаем пустые байты
        if (!c) continue;
        if ((u8)c == 0xFF) continue;

        if (c == 10) {                       // символ конца команды
            strings++;
            rnum[rcount] = '\0';             // завершение строки
            char *cmd;
            char *args;

            split_command(rnum, &cmd, &args);
            command comm;
            comm.cmd = cmd;
            comm.args = args;
            comm.runner = 2;
            execute_command(comm);      // выполняем команду
            rcount = 0;                      // готовимся к следующей команде
        } else {
            if (rcount < (int)sizeof(rnum)-1) {
                rnum[rcount++] = c;  // добавляем символ в rnum
            }
        }
    }


    // если последняя строка не закончилась \n, всё равно вызываем execute
    if (rcount > 0) {
        strings++;
        rnum[rcount] = '\0';
        char *cmd;
        char *args;
        split_command(rnum, &cmd, &args);
        command comm;
        comm.cmd = cmd;
        comm.args = args;
        comm.runner = 2;
        execute_command(comm);
        rcount = 0;
    }
    char buf[5];
    wsf("ss", "\nExecuting finished in string ", int_to_str(strings, buf, sizeof(buf)));
}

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
    if (ms == 0) return;
    u32 total_ticks = (1193182 / 1000) * ms;
    while (total_ticks > 0) {
        u16 count = (total_ticks > 65535) ? 65535 : (u16)total_ticks;
        total_ticks -= count;
        outb(0x43, 0x30);                 
        outb(0x40, count & 0xFF);
        outb(0x40, (count >> 8) & 0xFF);
        u16 current_value = count;
        while (current_value > 0) {
            outb(0x43, 0x00);
            u8 lsb = inb(0x40);
            u8 msb = inb(0x40);
            current_value = lsb | (msb << 8);
        }
    }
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
 
extern "C" void isr_handler(interrupt_frame *frame) {
    char buf[8];
    int_to_str((int)frame->int_no, buf, sizeof(buf));
 
    char bbuf[64] = {0};
    stradd(bbuf, "Exception_", buf);
 
    char full[96] = {0};
    stradd(full, bbuf, ": ");
    char full2[96] = {0};
    stradd(full2, full, exc_name((int)frame->int_no));
 
    Cpanic(full2);
}
 
void idt_init(void) {
    // Сначала всё обнуляем
    for (int i = 0; i < 256; i++) idt_set((u8)i, 0);

    // Исключения 0–31
    void (*handlers[32])(void) = {
        isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7,
        isr8, isr9, isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };
    for (int i = 0; i < 32; i++)
        idt_set((u8)i, (u32)handlers[i]);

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

    // Размаскировать только IRQ0
    outb(0x21, 0xFE);   // 11111110
    outb(0xA1, 0xFF);

    // ЗАГРУЖАЕМ IDT В ПРОЦЕССОР
    u32 idt_base = (u32)&idt[0];
    u16 idtr[3];
    idtr[0] = 256 * 8 - 1;
    idtr[1] = (u16)(idt_base & 0xFFFF);
    idtr[2] = (u16)((idt_base >> 16) & 0xFFFF);
    asm volatile("lidt %0" : : "m"(idtr));
}

extern "C" void irq_handler(interrupt_frame *frame) {
    // 1. Отправляем EOI (End of Interrupt)
    if (frame->int_no >= 40) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);

    // 2. Если сработал таймер (IRQ0 = прерывание 32)
    if (frame->int_no == 32) {
        thread_tick();
    }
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
            //u16 device_id = (vendor >> 16) & 0xFFFF;

            //char buf[8]; // f*ck buffers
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

void execute(void) {
    num[count - 1] = '\0';

    char* cmd;
    char* args;

    split_command(num, &cmd, &args);
    command comm;
    comm.cmd = cmd;
    comm.args = args;
    comm.runner = 1;
    execute_command(comm);
}

/*
void read_sector(u64 lba) {
    disk_read_lba((u32)lba, sector_buffer);
}
*/

void write_sector(u32 lba) {
    disk_write_lba(lba, sector_buffer);
}

void compile_script(u32 src, u32 dst);
void run_compiled(u32 mark);

#include "commands.inc"
// f*ck preprocesor

// compile_script: транслирует текстовый скрипт из файла src в компактный байткод
// в файле dst. Формат: [u8 command_index][null-terminated args] ... [0xFF]
// 0xFF в конце - явный маркер конца байткода (без него нули в хвосте последней
// части исполнялись бы как команда с индексом 0, то есть cls).
void compile_script(u32 src, u32 dst) {
    static u8 script_buffer[MAX_PARTS * PART_SIZE];
    static u8 dst_buffer[MAX_PARTS * PART_SIZE];
    memset(script_buffer, 0, MAX_PARTS * PART_SIZE);
    memset(dst_buffer, 0, MAX_PARTS * PART_SIZE);

    char rnum[128];
    int rcount = 0;
    int i = 0;
    u32 dst_ptr = 0;
    u16 strings = 0;

    u32 parts = count_sectors(src);
    if (parts > MAX_PARTS) parts = MAX_PARTS;
    u32 total_bytes = parts * PART_SIZE;

    u32 ncommands = sizeof(commands) / sizeof(commands[0]);

    for (; (u32)i < total_bytes; i++) {
        if (!(i % PART_SIZE)) readFilePart(src, i / PART_SIZE, &script_buffer[i]);
        char c = script_buffer[i];

        if (!c) continue;
        if ((u8)c == 0xFF) continue;

        if (c == 10) {
            strings++;
            rnum[rcount] = '\0';
            char *cmd;
            char *args;
            split_command(rnum, &cmd, &args);

            int command = -1;   // -1 = "не найдено", вместо 0 (индекс валидной команды cls!)
            for (u32 k = 0; k < ncommands; k++) {
                if (!strcmp(cmd, commands[k].name)) { command = (int)k; break; }
            }

            if (command < 0) {
                wsf("ss", "\nCompilation error: invalid command: ", cmd);
                return;
            }

            u32 arglen = args ? strlen(args) : 0;
            // нужно место под: индекс + args + '\0' + завершающий 0xFF
            if (dst_ptr + 1 + arglen + 1 + 1 > MAX_PARTS * PART_SIZE) {
                wsf("s", "\nCompilation error: output buffer full");
                return;
            }

            dst_buffer[dst_ptr++] = (u8)command;
            if (arglen) memcpy(&dst_buffer[dst_ptr], args, arglen);
            dst_ptr += arglen;
            dst_buffer[dst_ptr++] = '\0';

            rcount = 0;
        } else {
            if (rcount < (int)sizeof(rnum) - 1) {
                rnum[rcount++] = c;
            }
        }
    }

    // последняя строка без завершающего \n - тоже команда
    if (rcount > 0) {
        strings++;
        rnum[rcount] = '\0';
        char *cmd;
        char *args;
        split_command(rnum, &cmd, &args);

        int command = -1;
        for (u32 k = 0; k < ncommands; k++) {
            if (!strcmp(cmd, commands[k].name)) { command = (int)k; break; }
        }

        if (command < 0) {
            wsf("ss", "\nCompilation error: invalid command: ", cmd);
            return;
        }

        u32 arglen = args ? strlen(args) : 0;
        if (dst_ptr + 1 + arglen + 1 + 1 > MAX_PARTS * PART_SIZE) {
            wsf("s", "\nCompilation error: output buffer full");
            return;
        }

        dst_buffer[dst_ptr++] = (u8)command;
        if (arglen) memcpy(&dst_buffer[dst_ptr], args, arglen);
        dst_ptr += arglen;
        dst_buffer[dst_ptr++] = '\0';
    }

    dst_buffer[dst_ptr++] = 0xFF;   // маркер конца байткода

    u32 dst_parts = (dst_ptr + PART_SIZE - 1) / PART_SIZE;
    if (dst_parts == 0) dst_parts = 1;
    for (u32 k = 0; k < dst_parts; k++) setFile(dst, k, &dst_buffer[k * PART_SIZE]);

    char buf[5];
    wsf("ss", "\nCompilation finished in string ", int_to_str(strings, buf, sizeof(buf)));
}

// run_compiled: исполняет байткод, произведённый compile_script.
// Формат: [u8 command_index][null-terminated args] повторяется до конца буфера
// (нулевой байт command_index при отсутствии дальнейших данных завершает выполнение,
// поскольку commands[0]="cls" — валидная команда, конец распознаём по факту того,
// что за пределами реально записанных байт dst_buffer заполнен нулями, а
// "command_index=0 с пустой args" на THE VERY LAST iteration неотличим от cls;
// поэтому явно передаём длину байткода, а не полагаемся на сентинел).
void run_compiled(u32 mark) {
    static u8 buf[MAX_PARTS * PART_SIZE];
    memset(buf, 0xFF, MAX_PARTS * PART_SIZE);   // непрочитанный хвост = "конец байткода"
    u32 ncommands = sizeof(commands) / sizeof(commands[0]);

    u32 parts = count_sectors(mark);
    if (parts > MAX_PARTS) parts = MAX_PARTS;

    for (u32 p = 0; p < parts; p++) {
        readFilePart(mark, p, &buf[p * PART_SIZE]);
    }

    u32 total_bytes = parts * PART_SIZE;

    u32 pos = 0;
    while (pos < total_bytes) {
        u8 command = buf[pos];
        if (command == 0xFF) break;      // маркер конца байткода
        pos++;
        if (pos >= total_bytes) break;

        char *args = (char*)&buf[pos];
        u32 arglen = 0;
        while (pos + arglen < total_bytes && buf[pos + arglen] != 0) arglen++;
        pos += arglen;
        if (pos < total_bytes) pos++; // пропускаем сам '\0'

        if (command >= ncommands) {
            wsf("sd", "\nRuntime error: invalid command index ", (int)command);
            return;
        }

        cmd_args a = get_args(args);
        cmd_ret r = commands[command].func_ptr(a);
        if (r.errorcode) wsf("cdcs", '[', r.errorcode, ']', r.error);
    }
}

void execute_command(command comm) {
    int i = 0;
    u8 found = 0;
    for(; (u64)i < sizeof(commands) / sizeof(run_cmd); i++) if(strcmp(commands[i].name, comm.cmd) == 0) {
        cmd_args a = get_args(comm.args);
        cmd_ret r = commands[i].func_ptr(a);
        if(r.errorcode) wsf("\ncdcs", '[', r.errorcode, ']', r.error);
        found = 1;
        break;
    }

    if (!found) {
        u32 f = findFile(comm.cmd);
        if(f) {
            run_compiled(f);
        } else {
            put_char(newline);
            write_string("incorrect command");
        }
    }

    count = 0;
    for(int j = 0; j < 15; j++) num[j] = 0;
}

void kinit(void) {
    VGA_COLOR = 0x0F;
    clear_screen();
    init_terminals();
    core_state++;
    disk_init();
    core_state++;
    init_fs();
    if(!inited) {
        write_string("MAT not formatted, format? (y/n)");
        char choi = choice("nyNY");
        if(choi == 'y' || choi == 'Y') {
            char name[17];
            write_string("\ndrive label:");
            format(get_string(name, NO_TERM, 16, 0b101));
            clear_screen();
        }
    }
    core_state++;
    s16 t_utc = settings_read(0);
    if(t_utc != -1) utc = t_utc;
    core_state++;

    write_string("greenOS bootloader\npress any key to boot");
    core_state++;
    wait_keypress();
    clear_screen();
    VGA_COLOR = 0x02;
    for(u8 i = 0; i < (sizeof(terminals) / sizeof(terminal)); i++) thread_create(kmain, i);
    ser_putc('i');
    // 1. Настраиваем таймер PIT (канал 0, генератор меандра Mode 3, ~100 Гц)
    u32 divisor = 1193180 / 100;
    outb(0x43, 0x36);                       // Канал 0, чтение/запись младший+старший байт, Mode 3
    outb(0x40, (u8)(divisor & 0xFF));       // Младший байт делителя
    outb(0x40, (u8)((divisor >> 8) & 0xFF));// Старший байт делителя
    // 2. Перепроверяем маски PIC (открываем только IRQ0 = 11111110b)
    outb(0x21, 0xFE);
    outb(0xA1, 0xFF);
    // 3. Сбрасываем возможный зависший EOI в контроллере PIC
    outb(0x20, 0x20);
    // 4. Разрешаем прерывания и уходим в kidle()
    asm volatile("sti");
    ser_putc('j');
    core_state++;
}

void kmain(u8 term) {
    ser_putc('k');
    terminals[term].write_string("greenOS\n>");
    automs = 1;
    for (;;) {
        if(termin != term) {
            thread_yield();
            continue; //thread_yield ыглядит нерабочим
        }
        char c = read_key(1);
        if (c == '\b') {
            if (count > 0) {
                count--;
                num[count] = 0;
                terminals[term].del_symbol();
            }
            continue;
        }
        num[count] = c;
        count++;
        if (c == 9) {
            count--;
            for (int i = 0; i < tab_len; i++) {
                num[count] = ' ';
                count++;
                terminals[term].put_char(' ');
            }
            continue;
        }
        if (c == 10) execute();
        if (c != 8 && c != 9) terminals[term].put_char(c);
        if (c == 10) terminals[term].put_char('>');
    }
}

void kidle(void) {
    ser_putc('l');
    while(true) {

    }
}

extern "C" __attribute__((section(".text.start")))
void _start(void) {
    clear_bss();
    idt_init();
    __asm__ __volatile__(
        ".intel_syntax noprefix\n"
        "mov eax, cr0\n"
        "and eax, ~(1 << 2)\n"
        "and eax, ~(1 << 3)\n"
        "mov cr0, eax\n"
        "fninit\n"
        ".att_syntax prefix\n"
        ::: "eax"
    );
    cxx_init();   // конструкторы глобальных объектов C++
    kinit();
    //kmain tis called in kinit
    kidle();
    ser_putc('m');
    Cpanic("Kernel process stopped working");
    for (;;) {
        __asm__ __volatile__("cli; hlt");
    }
}