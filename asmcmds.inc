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

extern int read_select;
extern u8 sector_buffer[PART_SIZE];
extern char tab_len;
extern u8 utc;
extern u8 inited;
extern u8 termin;

void compile_script(u32 src, u32 dst);
void scan_pci(void);
void Cpanic(char *err);
void delay(unsigned int ms);
#endif

#define CHECK_ADDR(a) do { if(!*memory || (a) >= *mem_size) RET_ERRCODE(1, "Address out of range"); } while(0)

// -------------------
// --- ИНСТРУМЕНТЫ ---
// -------------------

cmd_ret cmd_alloc(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 size = args.num[0];
	if(!size || size > 65535) RET_ERRCODE(1, "Wrong size");
	u8 *m = new u8[size];
	if(!m) RET_ERRCODE(2, "Out of memory");
	if(*memory) delete[] *memory;
	*memory = m;
	*mem_size = size;
	memset(m, 0, size);
	return ret;
}

cmd_ret cmd_delay(asm_args args, u8, u8 **, u16 *, u32*) {
	cmd_ret ret;
	u32 ms = args.num[0];
	if(!ms || ms > 60000) RET_ERRCODE(1, "Wrong delay");
	delay(ms);
	return ret;
}

// --------------------
// --- ВВОД И ВЫВОД ---
// --------------------

cmd_ret cmd_setch(asm_args args, u8 termin, u8 **, u16 *, u32*) {
	cmd_ret ret;
	u16 x = args.num[0] % 80;
	u16 y = args.num[1] % 25;
	u8 c  = args.num[2];
	terminals[termin].set_char(x, y, c);
	return ret;
}

cmd_ret cmd_setcol(asm_args args, u8 termin, u8 **, u16 *, u32*) {
	cmd_ret ret;
	u16 x = args.num[0] % 80;
	u16 y = args.num[1] % 25;
	u16 c = args.num[2];
	terminals[termin].set_color(x, y, c);
	return ret;
}

cmd_ret cmd_clear(asm_args, u8 termin, u8 **, u16 *, u32*) {
	cmd_ret ret;
	terminals[termin].clear_screen();
	return ret;
}


cmd_ret cmd_in(asm_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 a = args.num[0];
	CHECK_ADDR(a);
	(*memory)[a] = read_key(1, termin);
	return ret;
}

cmd_ret cmd_key(asm_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 a = args.num[0];
	CHECK_ADDR(a);
	(*memory)[a] = get_key(termin);
	return ret;
}

cmd_ret cmd_set(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 a = args.num[0];
	u32 s = args.num[1];
	CHECK_ADDR(a);
	(*memory)[a] = (u8)s;
	return ret;
}

// --------------
// --- ПРЫЖКИ ---
// --------------

cmd_ret cmd_jmp(asm_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	*ip = args.num[0];
	return ret;
}

cmd_ret cmd_je(asm_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	if(args.num[0] == args.num[1]) *ip = args.num[2];
	return ret;
}

cmd_ret cmd_jne(asm_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	if(args.num[0] != args.num[1]) *ip = args.num[2];
	return ret;
}

cmd_ret cmd_jg(asm_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	if(args.num[0] > args.num[1]) *ip = args.num[2];
	return ret;
}

cmd_ret cmd_js(asm_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	if(args.num[0] < args.num[1]) *ip = args.num[2];
	return ret;
}

// ------------------
// --- МАТЕМАТИКА ---
// ------------------

cmd_ret cmd_add(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 v1 = args.num[0];
	u32 v2 = args.num[1];
	u32 o  = args.num[2];
	CHECK_ADDR(o);
	if(v1 > 255 || v2 > 255 || v1 + v2 > 255) RET_ERRCODE(1, "Overflow");
	(*memory)[o] = v1 + v2;
	return ret;
}

cmd_ret cmd_sub(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 v1 = args.num[0];
	u32 v2 = args.num[1];
	u32 o  = args.num[2];
	CHECK_ADDR(o);
	if(v1 > 255 || v1 < v2) RET_ERRCODE(1, "Negative result");
	(*memory)[o] = v1 - v2;
	return ret;
}

cmd_ret cmd_mul(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 v1 = args.num[0];
	u32 v2 = args.num[1];
	u32 o  = args.num[2];
	CHECK_ADDR(o);
	if(v1 > 255 || v2 > 255 || v1 * v2 > 255) RET_ERRCODE(1, "Overflow");
	(*memory)[o] = v1 * v2;
	return ret;
}

cmd_ret cmd_div(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 v1 = args.num[0];
	u32 v2 = args.num[1];
	u32 o  = args.num[2];
	CHECK_ADDR(o);
	if(!v2) RET_ERRCODE(1, "Division by zero");
	(*memory)[o] = v1 / v2;
	return ret;
}

cmd_ret cmd_mod(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 v1 = args.num[0];
	u32 v2 = args.num[1];
	u32 o  = args.num[2];
	CHECK_ADDR(o);
	if(!v2) RET_ERRCODE(1, "Division by zero");
	(*memory)[o] = v1 % v2;
	return ret;
}

cmd_ret cmd_inc(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 o = args.num[0];
	CHECK_ADDR(o);
	(*memory)[o]++;
	return ret;
}

cmd_ret cmd_dec(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 o = args.num[0];
	CHECK_ADDR(o);
	(*memory)[o]--;
	return ret;
}

// --------------
// --- CТРОКИ ---
// --------------

cmd_ret cmd_putc(asm_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u8 x = args.num[0] % 80;
	u8 y = args.num[1] % 25;
	u32 a = args.num[2];
	CHECK_ADDR(a);
	while(x < 80 && a < *mem_size && (*memory)[a]) terminals[termin].set_char(x++, y, (*memory)[a++]);
	return ret;
}

cmd_ret cmd_sets(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 a = args.num[0];
	CHECK_ADDR(a);
	u32 len = strlen(args.str) + 1;
	if(len > *mem_size - a) RET_ERRCODE(1, "String does not fit");
	memcpy(&(*memory)[a], args.str, len);
	return ret;
}

// -------------
// --- ФАЙЛЫ ---
// -------------

cmd_ret cmd_fopen(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 name = args.num[0];
	u32 dst  = args.num[1];
	CHECK_ADDR(name);
	CHECK_ADDR(dst);
	if(dst + 4 > *mem_size) RET_ERRCODE(1, "Address out of range");
	if(!inited) RET_ERRCODE(6, "Disk not initialised");
	u32 end = name;
	while(end < *mem_size && (*memory)[end]) end++;
	if(end == name || end == *mem_size) RET_ERRCODE(5, "Wrong file name");
	u32 mark = findFile((const char*)&(*memory)[name]);
	memcpy(&(*memory)[dst], &mark, 4);
	return ret;
}

cmd_ret cmd_fnew(asm_args args, u8 termin, u8 **memory, u16 *mem_size, u32 *ip) {
	cmd_ret ret = cmd_fopen(args, termin, memory, mem_size, ip);
	if(ret.errorcode) return ret;
	u32 name = args.num[0];
	u32 dst  = args.num[1];
	u32 mark;
	memcpy(&mark, &(*memory)[dst], 4);
	if(mark) return ret;
	mark = createFile((const char*)&(*memory)[name]);
	if(!mark) RET_ERRCODE(2, "Cannot create file");
	memcpy(&(*memory)[dst], &mark, 4);
	return ret;
}

cmd_ret cmd_fread(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 m    = args.num[0];
	u32 part = args.num[1];
	u32 a    = args.num[2];
	CHECK_ADDR(m);
	CHECK_ADDR(a);
	if(m + 4 > *mem_size) RET_ERRCODE(1, "Address out of range");
	u32 mark;
	memcpy(&mark, &(*memory)[m], 4);
	if(!mark) RET_ERRCODE(4, "File not opened");
	if(part >= MAX_PARTS) RET_ERRCODE(1, "Wrong part");

	u8 buf[PART_SIZE] = {};
	readFilePart(mark, part, buf);   // части нет - буфер остаётся нулевым
	u32 n = *mem_size - a;
	if(n > PART_SIZE) n = PART_SIZE;
	memcpy(&(*memory)[a], buf, n);
	return ret;
}

cmd_ret cmd_fwrite(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 m    = args.num[0];
	u32 part = args.num[1];
	u32 a    = args.num[2];
	CHECK_ADDR(m);
	CHECK_ADDR(a);
	if(m + 4 > *mem_size) RET_ERRCODE(1, "Address out of range");
	u32 mark;
	memcpy(&mark, &(*memory)[m], 4);
	if(!mark) RET_ERRCODE(4, "File not opened");
	if(part >= MAX_PARTS) RET_ERRCODE(1, "Wrong part");

	u8 buf[PART_SIZE] = {};
	u32 n = *mem_size - a;
	if(n > PART_SIZE) n = PART_SIZE;
	memcpy(buf, &(*memory)[a], n);
	setFile(mark, part, buf);
	return ret;
}

cmd_ret cmd_fsize(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 m   = args.num[0];
	u32 dst = args.num[1];
	CHECK_ADDR(m);
	CHECK_ADDR(dst);
	if(m + 4 > *mem_size) RET_ERRCODE(1, "Address out of range");
	u32 mark;
	memcpy(&mark, &(*memory)[m], 4);
	if(!mark) RET_ERRCODE(4, "File not opened");
	u32 n = count_sectors(mark);
	(*memory)[dst] = n > 255 ? 255 : n;
	return ret;
}

cmd_ret cmd_fdel(asm_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	u32 m = args.num[0];
	CHECK_ADDR(m);
	if(m + 4 > *mem_size) RET_ERRCODE(1, "Address out of range");
	u32 mark;
	memcpy(&mark, &(*memory)[m], 4);
	if(!mark) RET_ERRCODE(4, "File not opened");
	deleteFile(mark);
	memset(&(*memory)[m], 0, 4);
	if((u32)read_select == mark) read_select = 0;
	return ret;
}

#undef CHECK_ADDR

const asm_cmd asmcmds[] = {
	ASMCMD(alloc, "n"),
	ASMCMD(setch, "nnn"),
	ASMCMD(setcol, "nnn"),
	ASMCMD(in, "n"),
	ASMCMD(set, "nn"),
	ASMCMD(jmp, "j"),
	ASMCMD(je, "nnj"),
	ASMCMD(jne, "nnj"),
	ASMCMD(add, "nnn"),
	ASMCMD(sub, "nnn"),
	ASMCMD(mul, "nnn"),
	ASMCMD(div, "nnn"),
	ASMCMD(inc, "n"),
	ASMCMD(dec, "n"),
	ASMCMD(putc, "nnn"),
	ASMCMD(sets, "ns"),
	ASMCMD(fopen, "nn"),
	ASMCMD(fnew, "nn"),
	ASMCMD(fread, "nnn"),
	ASMCMD(fwrite, "nnn"),
	ASMCMD(fsize, "nn"),
	ASMCMD(fdel, "n"),
	ASMCMD(key, "n"),
	ASMCMD(delay, "n"),
	ASMCMD(mod, "nnn"),
	ASMCMD(clear, ""),
	ASMCMD(jg, "nnj"),
	ASMCMD(js, "nnj"),
};
