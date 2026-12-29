#ifdef __INTELLISENSE__
#include "lib/in-out.h"
#include "lib/video.h"
#include "lib/keyboard.h"
#include "lib/string.h"
#include "lib/fs.h"
#include "lib/settings.h"
#include "lib/command.h"
#include "lib/thread.h"
#include "lib/process.h"
#include "lib/HAL/hal-power.h"
#include "lib/HAL/hal-time.h"

extern int read_select;
extern u8 sector_buffer[PART_SIZE];
extern char tab_len;
extern u8 utc;
extern u8 inited;
extern u8 termin;

void scan_pci(void);
void Cpanic(char *err);
void delay(unsigned int ms);
void compile_script(u32 src, u32 dst);
#endif

extern const run_cmd commands[];
extern const u32 commands_count;

cmd_ret cmd_cls(cmd_args args, u8 termin) {
	(void)args;
	terminals[termin].clear_screen();
	cmd_ret ret;
	ret.errorcode = 0;
	return ret;
}

cmd_ret cmd_color(cmd_args args, u8 termin) {
	cmd_ret ret;
	ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    u8 prev_color = terminals[termin].VVGA_COLOR;
	terminals[termin].VVGA_COLOR = (str_to_hex(get_arg(args, 0)[0]) << 4) | str_to_hex(get_arg(args, 0)[1]);
    if(!terminals[termin].VVGA_COLOR) {
        terminals[termin].VVGA_COLOR = prev_color;
        RET_ERRCODE(1, "Incorrect color");
    }
    VGA_COLOR = terminals[termin].VVGA_COLOR;
	return ret;
}

cmd_ret cmd_echo(cmd_args args, u8 termin) {
    terminals[termin].put_char('\n');
    terminals[termin].write_string(get_arg(args, 0));
	cmd_ret ret;
	ret.errorcode = 0;
	return ret;
}

cmd_ret cmd_delay(cmd_args args, u8) {
	cmd_ret ret;
	ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    int del = str_to_int(get_arg(args, 0));
    if(del <= 0 || del >= 100000) {
		RET_ERRCODE(1, "Invalid delay");
    }
    else delay(del);
	return ret;
}

cmd_ret cmd_dumb(cmd_args args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
		RET_ERRCODE(2, "No file selected");
    }
    terminals[termin].put_char('\n');
    readFilePart(read_select, str_to_int(get_arg(args, 0)), sector_buffer);

    for (u32 i = 0; i < PART_SIZE; i += 16) {
        terminals[termin].wsf("dc ", i, ':');

        for (int j = 0; j < 16; j++) {
            if(i + j >= PART_SIZE) continue;
            u8 b = sector_buffer[i + j];
            char hex[3] = {0};
            hex[0] = (b >> 4) < 10 ? '0' + (b >> 4) : 'A' + ((b >> 4) - 10);
            hex[1] = (b & 0x0F) < 10 ? '0' + (b & 0x0F) : 'A' + ((b & 0x0F) - 10);
            hex[2] = '\0';
            terminals[termin].wsf("s ", hex);
        }

        terminals[termin].write_string(" |");
        for (int j = 0; j < 16; j++) {
            u8 c = sector_buffer[i + j];
            if (c > 10) terminals[termin].put_char(c);
            else terminals[termin].put_char_color('.', 0x70);
        }
        char u = read_key(0, termin);
        if (u == 27) break;
        terminals[termin].write_string("|\n");
    }
    return ret;
}

cmd_ret cmd_info(cmd_args args, u8 termin) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    file f = getFile(read_select);
    terminals[termin].wsf("ssxsssdsd", 
        "\nMode: 32bit", 
        "\nColor: ", terminals[termin].VVGA_COLOR, 
        "\nSelect: ", f.path, 
        "\nDisk size: ", data_sectors_total, 
        "\nThreads: ", thread_count()
    );
    return ret;
}

cmd_ret cmd_strwrite(cmd_args args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
		RET_ERRCODE(2, "No file selected");
    }
    for (u32 i = 0; i < PART_SIZE; i++) sector_buffer[i] = 0;

    terminals[termin].put_char('\n');
    get_string((char*)sector_buffer, 27, PART_SIZE, 0b011, termin);
    setFile(read_select, str_to_int(get_arg(args, 0)), sector_buffer);
    for (u32 i = 0; i < PART_SIZE; i++) sector_buffer[i] = 0;
    return ret;
}

cmd_ret cmd_write(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
    if(args.amount < 2) {
        RET_ERRCODE(3, "Insufficient arguments");
    }
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
        RET_ERRCODE(2, "No file selected");
    }
    for (u32 i = 0; i < PART_SIZE; i++) sector_buffer[i] = 0;

    int pos = 0;
    for (int j = 1; j < args.amount && pos < PART_SIZE - 1; j++) {
        if (j > 1 && pos < PART_SIZE - 1) sector_buffer[pos++] = ' ';  // разделитель между склеенными аргументами
        int i = 0;
        while (get_arg(args, j)[i] && pos < PART_SIZE - 1) {
            sector_buffer[pos++] = get_arg(args, j)[i];
            i++;
        }
    }

    setFile(read_select, str_to_int(get_arg(args, 0)), sector_buffer);

    for (u32 k = 0; k < PART_SIZE; k++) sector_buffer[k] = 0;
    return ret;
}

cmd_ret cmd_read(cmd_args args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
		RET_ERRCODE(2, "No file selected");
    }
    for (u32 i = 0; i < PART_SIZE; i++) sector_buffer[i] = 0;
    readFilePart(read_select, str_to_int(get_arg(args, 0)), sector_buffer);
    terminals[termin].put_char('\n');
    for (u32 i = 0; i < PART_SIZE; i++)
        if (sector_buffer[i]) terminals[termin].put_char(sector_buffer[i]);
    return ret;
}

cmd_ret cmd_select(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    u32 mark = findFile(get_arg(args, 0));
    if (mark == 0) {
		RET_ERRCODE(4, "File not found");
    }
    read_select = mark;
    return ret;
}

cmd_ret cmd_tab(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    tab_len = str_to_int(get_arg(args, 0));
    return ret;
}

cmd_ret cmd_charmap(cmd_args args, u8 termin) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    for (int i = 10; i < 256; i++) terminals[termin].wsf("ccdc", i, '|', i, newline);
    return ret;
}

cmd_ret cmd_scan_pci(cmd_args args, u8) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    scan_pci();
    return ret;
}

cmd_ret cmd_panic(cmd_args args, u8) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    Cpanic("err_generated_manually");
    return ret; // недостижимо
}

cmd_ret cmd_reboot(cmd_args args, u8) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    power_reboot();
	while(1); // NO MORE DEAD CODE BUGS
    return ret;
}

cmd_ret cmd_shutdown(cmd_args, u8 termin) {
	cmd_ret ret;
	make_syscall({SYS_SHUTDOWN, termin, thread_self_id(), nullptr});
	return ret;
}

cmd_ret cmd_touch(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    char *path = get_arg(args, 0);
    if (findFile(path)) {
        RET_ERRCODE(8, "File already exists");
    }
    if (!createFile(path)) {
        RET_ERRCODE(7, "Cannot create file");
    }
    return ret;
}

cmd_ret cmd_del(cmd_args args, u8) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
		RET_ERRCODE(2, "No file selected");
    }
    deleteFile(read_select);
    read_select = 0;
    return ret;
}

cmd_ret cmd_dir(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    put_char(newline);
    if (args.amount >= 1) listFiles(write_string, get_arg(args, 0));
    else listFiles(write_string, terminals[termin].path);
    return ret;
}

cmd_ret cmd_in(cmd_args args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 2) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    char mode = get_arg(args, 0)[0];
    u16 port = str_to_int(get_arg(args, 1));
    char buf[9];
    put_char(newline);
    if (mode == 'b') terminals[termin].write_string(int_to_str(inb(port), buf, 5));
    if (mode == 'w') terminals[termin].write_string(int_to_str(inw(port), buf, 9));
    if (mode == 'l') terminals[termin].write_string(int_to_str(inl(port), buf, 9));
    return ret;
}

cmd_ret cmd_out(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 3) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    char mode = get_arg(args, 0)[0];
    u16 port = str_to_int(get_arg(args, 1));
    u32 val = str_to_int(get_arg(args, 2));
    if (mode == 'b') outb(port, val);
    if (mode == 'w') outw(port, val);
    if (mode == 'l') outl(port, val);
    return ret;
}

cmd_ret cmd_time(cmd_args args, u8 termin) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    datetime t = time_now(utc);
    terminals[termin].wsf("cdcdcd", newline, t.hour, ':', t.minute, ':', t.second);
    return ret;
}

cmd_ret cmd_date(cmd_args args, u8 termin) {
    (void)args;
    cmd_ret ret;
    ret.errorcode = 0;
    datetime t = time_now(utc);
    terminals[termin].wsf("cdcdcd", newline, t.day, '.', t.month, space, t.year);
    return ret;
}

cmd_ret cmd_utc(cmd_args args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        terminals[termin].wsf("\nsd", "UTC: +", utc);
		return ret;
	}
    s16 t_utc = str_to_int(get_arg(args, 0));
    if(t_utc != -1) utc = t_utc;
    settings_write(0, utc);
    return ret;
}

cmd_ret cmd_format(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
	format(get_arg(args, 0));
    return ret;
}

cmd_ret cmd_compile(cmd_args args, u8) {
    cmd_ret ret;
    ret.errorcode = 0;
	if(args.amount < 1) {
        RET_ERRCODE(3, "Insufficient arguments");
	}
    if (!inited) {
        RET_ERRCODE(6, "Disk not initialised");
    }
    if (read_select == 0) {
        RET_ERRCODE(2, "No file selected");
    }
    u32 dst = findFile(get_arg(args, 0));
    if(dst) {
        compile_script(read_select, dst);
        return ret;
    } else {
        RET_ERRCODE(5, "Incorrect destination");
    }
}

cmd_ret cmd_help(cmd_args, u8 termin) {
    cmd_ret ret;
    ret.errorcode = 0;
	for (int i = 0; (u64)i < commands_count; i++) { 
        terminals[termin].wsf("\ns", commands[i].name);
        if(!(i%(VGA_HEIGHT))) read_key(1, termin);
    }
    return ret;
}

cmd_ret cmd_termin(cmd_args args, u8 termin_) {
	cmd_ret ret;
	ret.errorcode = 0;
	if(args.amount < 1) {
        terminals[termin_].wsf("cd", newline, termin);
        return ret;
	}
    u8 trm = str_to_int(get_arg(args, 0));
    if(trm > 9) {
		RET_ERRCODE(1, "Invalid terminal");
    }
    else {
        syscall call = {SYS_SWITCH_TERMINAL, trm, thread_self_id(), terminal_arg(5)};
        make_syscall(call);
    }
	return ret;
}

cmd_ret cmd_cd(cmd_args args, u8 termin) {
	cmd_ret ret;
	ret.errorcode = 0;
	if(args.amount < 1) {
		RET_ERRCODE(1, "Insufficient arguments");
	}
    u32 len = strlen(get_arg(args, 0));
	if(len > 127) len = 127;
	memcpy(terminals[termin].path, get_arg(args, 0), len);
	terminals[termin].path[len] = 0;
    return ret;
}

cmd_ret cmd_crash(cmd_args args, u8 termin) {
	cmd_ret ret;
	ret.errorcode = 0;
	if(args.amount < 1) {
		terminals[termin].write_string("\n0 #DE  1 #DB  2 NMI  3 #BP  4 #OF  5 #BR  6 #UD  7 #NM  8 #DF");
		terminals[termin].write_string("\n11 #NP  12 #SS  13 #GP  16 #MF  19 #XM");
		terminals[termin].write_string("\nsoftware int only: 9 10 15 17 18 20-31");
		terminals[termin].write_string("\ntriple - triple fault (reboot)");
		return ret;
	}
	const char *a = get_arg(args, 0);
	if(a[0] == 't') {
		// пустая IDT + исключение: #GP не доставить -> #DF не доставить -> triple fault
		u16 empty_idt[3] = {0, 0, 0};
		asm volatile("lidt %0\n\t"
		             "int3" : : "m"(empty_idt));
		return ret;
	}
	int n = str_to_int(a);
	switch(n) {
		case 0: // #DE: деление на ноль
			asm volatile("xor %%edx, %%edx\n\t"
			             "xor %%ecx, %%ecx\n\t"
			             "mov $1, %%eax\n\t"
			             "div %%ecx" ::: "eax", "ecx", "edx");
			break;
		case 1: // #DB: взведённый trap flag, исключение после следующей инструкции
			asm volatile("pushf\n\t"
			             "orl $0x100, (%%esp)\n\t"
			             "popf\n\t"
			             "nop\n\t"
			             "nop" ::: "memory", "cc");
			break;
		case 2:  asm volatile("int $2"); break;  // NMI
		case 3:  asm volatile("int3"); break;    // #BP
		case 4: // #OF: переполнение + into
			asm volatile("mov $0x7F, %%al\n\t"
			             "add $1, %%al\n\t"
			             "into" ::: "eax", "cc");
			break;
		case 5: { // #BR: индекс вне границ [0..1]
			s32 bounds[2] = {0, 1};
			asm volatile("bound %%eax, %0" : : "m"(bounds), "a"(100));
			break;
		}
		case 6:  asm volatile("ud2"); break;     // #UD
		case 7: // #NM: CR0.TS=1 и любая команда FPU
			asm volatile("mov %%cr0, %%eax\n\t"
			             "or $8, %%eax\n\t"
			             "mov %%eax, %%cr0\n\t"
			             "fnop" ::: "eax");
			break;
		case 8: { // #DF: у вектора 13 снимаем present, затем вызываем #GP
			struct { u16 limit; u32 base; } __attribute__((packed)) idtr;
			asm volatile("sidt %0" : "=m"(idtr));
			((u8 *)idtr.base)[13 * 8 + 5] &= 0x7F;
			asm volatile("mov $0x28, %%ax\n\t"
			             "mov %%ax, %%ds" ::: "ax");
			break;
		}
		case 11: // #NP: сегмент 0x20 помечаем неприсутствующим и грузим
		case 12: { // #SS: то же, но в SS
			struct { u16 limit; u32 base; } __attribute__((packed)) gdtr;
			asm volatile("sgdt %0" : "=m"(gdtr));
			((u8 *)gdtr.base)[0x20 + 5] &= 0x7F;
			if(n == 11) asm volatile("mov $0x20, %%ax\n\tmov %%ax, %%es" ::: "ax");
			else        asm volatile("mov $0x20, %%ax\n\tmov %%ax, %%ss" ::: "ax");
			break;
		}
		case 13: // #GP: селектор за пределами GDT
			asm volatile("mov $0x28, %%ax\n\t"
			             "mov %%ax, %%ds" ::: "ax");
			break;
		case 16: { // #MF: x87 с размаскированной invalid operation (sqrt(-1)), CR0.NE=1
			u16 cw;
			asm volatile("mov %%cr0, %%eax\n\t"
			             "or $0x22, %%eax\n\t"
			             "and $0xFFFFFFF3, %%eax\n\t"
			             "mov %%eax, %%cr0\n\t"
			             "fninit\n\t"
			             "fnstcw %0\n\t"
			             "andw $0xFFFE, %0\n\t"
			             "fldcw %0\n\t"
			             "fld1\n\t"
			             "fchs\n\t"
			             "fsqrt\n\t"
			             "fwait" : "=m"(cw) : : "eax");
			break;
		}
		case 19: { // #XM: SSE с размаскированной invalid operation (0/0)
			u32 mx;
			asm volatile("mov %%cr0, %%eax\n\t"
			             "and $0xFFFFFFF3, %%eax\n\t"
			             "or $2, %%eax\n\t"
			             "mov %%eax, %%cr0\n\t"
			             "mov %%cr4, %%eax\n\t"
			             "or $0x600, %%eax\n\t"
			             "mov %%eax, %%cr4\n\t"
			             "stmxcsr %0\n\t"
			             "andl $0xFFFFFF7F, %0\n\t"
			             "ldmxcsr %0\n\t"
			             "xorps %%xmm0, %%xmm0\n\t"
			             "xorps %%xmm1, %%xmm1\n\t"
			             "divps %%xmm1, %%xmm0" : "=m"(mx) : : "eax");
			break;
		}
#define CRASH_INT(v) case v: asm volatile("int $" #v); break;
		CRASH_INT(9)  CRASH_INT(10) CRASH_INT(15) CRASH_INT(17) CRASH_INT(18)
		CRASH_INT(20) CRASH_INT(21) CRASH_INT(22) CRASH_INT(23)
		CRASH_INT(24) CRASH_INT(25) CRASH_INT(26) CRASH_INT(27)
		CRASH_INT(28) CRASH_INT(29) CRASH_INT(30) CRASH_INT(31)
#undef CRASH_INT
		default:
			RET_ERRCODE(1, "Unknown exception (14: no paging)");
	}
	return ret;
}

cmd_ret cmd_kill(cmd_args args, u8) {
	cmd_ret ret;
	if(args.amount < 1) RET_ERRCODE(1, "Insufficient arguments");
	const char *a = get_arg(args, 0);
	int pid = (a[0] >= '0' && a[0] <= '9') ? str_to_int(a) : process_find(a);
	if(pid < 0 || pid >= PROCESS_MAX) RET_ERRCODE(9, "Incorrect process name or PID");
	switch(process_kill((u8)pid)) {
		case 1: RET_ERRCODE(9, "No such process");
		case 2: RET_ERRCODE(9, "Cannot kill kernel");
	}
	return ret;
}

const run_cmd commands[] = {
	COMMAND(cls),
    COMMAND(color),
    COMMAND(echo),
    COMMAND(delay),
    COMMAND(dumb),
    COMMAND(info),
    COMMAND(strwrite),
    COMMAND(write),
    COMMAND(read),
    COMMAND(select),
    COMMAND(tab),
    COMMAND(charmap),
    {cmd_scan_pci, "scan_pci"},
    {cmd_panic, "panic"},
    {cmd_reboot, "reboot"},
    COMMAND(shutdown),
    {cmd_touch, "touch"},
    {cmd_del, "del"},
    {cmd_dir, "dir"},
    COMMAND(in),
    COMMAND(out),
    COMMAND(time),
    COMMAND(date),
    COMMAND(utc),
    COMMAND(format),
    COMMAND(compile),
    COMMAND(help),
    COMMAND(termin),
    COMMAND(cd),
    COMMAND(crash),
    COMMAND(kill),
};

const u32 commands_count = sizeof(commands) / sizeof(run_cmd);