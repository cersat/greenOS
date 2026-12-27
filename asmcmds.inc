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
static char* const VGA;

void compile_script(u32 src, u32 dst);
void scan_pci(void);
void Cpanic(char *err);
void delay(unsigned int ms);
void rtc_wait(void);
u8 rtc_read(u8 reg);
#endif

#define NEED(n)      do { if(args.amount < (n)) RET_ERRCODE(3, "Insufficient arguments"); } while(0)
#define CHECK_ADDR(a) do { if(!*memory || (a) >= *mem_size) RET_ERRCODE(1, "Address out of range"); } while(0)
#define ARG(n)       get_address(memory, *mem_size, get_arg(args, (n)))

cmd_ret cmd_alloc(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(1);
	u32 size = ARG(0);
	if(!size || size > 65535) RET_ERRCODE(1, "Wrong size");
	u8 *m = new u8[size];
	if(!m) RET_ERRCODE(2, "Out of memory");
	if(*memory) delete[] *memory;
	*memory = m;
	*mem_size = size;
	memset(m, 0, size);
	return ret;
}

cmd_ret cmd_setch(cmd_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u16 x = ARG(0) % 80;
	u16 y = ARG(1) % 25;
	u8 c  = ARG(2);
	terminals[termin].set_char(x, y, c);
	return ret;
}

cmd_ret cmd_setcol(cmd_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u16 x = ARG(0) % 80;
	u16 y = ARG(1) % 25;
	u16 c = ARG(2);
	terminals[termin].set_color(x, y, c);
	return ret;
}

cmd_ret cmd_in(cmd_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(1);
	u32 a = ARG(0);
	CHECK_ADDR(a);
	(*memory)[a] = read_key(1, termin);
	return ret;
}

cmd_ret cmd_set(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(2);
	u32 a = ARG(0);
	u32 s = ARG(1);
	CHECK_ADDR(a);
	(*memory)[a] = (u8)s;
	return ret;
}

cmd_ret cmd_jmp(cmd_args args, u8, u8 **, u16 *, u32* ip) {
	cmd_ret ret;
	NEED(1);
	int a = str_to_int(get_arg(args, 0));
	if(a < 0) RET_ERRCODE(1, "Wrong arguments");
	*ip = a;
	return ret;
}

cmd_ret cmd_je(cmd_args args, u8, u8 **memory, u16 *mem_size, u32* ip) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	int a = str_to_int(get_arg(args, 2));
	if(a < 0) RET_ERRCODE(1, "Wrong arguments");
	if(v1 == v2) *ip = a;
	return ret;
}

cmd_ret cmd_jne(cmd_args args, u8, u8 **memory, u16 *mem_size, u32* ip) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	int a = str_to_int(get_arg(args, 2));
	if(a < 0) RET_ERRCODE(1, "Wrong arguments");
	if(v1 != v2) *ip = a;
	return ret;
}

cmd_ret cmd_add(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	u32 o  = ARG(2);
	CHECK_ADDR(o);
	if(v1 > 255 || v2 > 255 || v1 + v2 > 255) RET_ERRCODE(1, "Overflow");
	(*memory)[o] = v1 + v2;
	return ret;
}

cmd_ret cmd_sub(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	u32 o  = ARG(2);
	CHECK_ADDR(o);
	if(v1 > 255 || v1 < v2) RET_ERRCODE(1, "Negative result");
	(*memory)[o] = v1 - v2;
	return ret;
}

cmd_ret cmd_mul(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	u32 o  = ARG(2);
	CHECK_ADDR(o);
	if(v1 > 255 || v2 > 255 || v1 * v2 > 255) RET_ERRCODE(1, "Overflow");
	(*memory)[o] = v1 * v2;
	return ret;
}

cmd_ret cmd_div(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 v1 = ARG(0);
	u32 v2 = ARG(1);
	u32 o  = ARG(2);
	CHECK_ADDR(o);
	if(!v2) RET_ERRCODE(1, "Division by zero");
	(*memory)[o] = v1 / v2;
	return ret;
}

cmd_ret cmd_inc(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(1);
	u32 o = ARG(0);
	CHECK_ADDR(o);
	(*memory)[o]++;
	return ret;
}

cmd_ret cmd_dec(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(1);
	u32 o = ARG(0);
	CHECK_ADDR(o);
	(*memory)[o]--;
	return ret;
}

cmd_ret cmd_putc(cmd_args args, u8 termin, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u8 x = ARG(0) % 80;
	u8 y = ARG(1) % 25;
	u32 a = ARG(2);
	CHECK_ADDR(a);
	while(x < 80 && a < *mem_size && (*memory)[a]) terminals[termin].set_char(x++, y, (*memory)[a++]);
	return ret;
}

cmd_ret cmd_sets(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(2);
	u32 a = ARG(0);
	char *s = get_arg(args, 1);
	CHECK_ADDR(a);
	u32 len = strlen(s) + 1;
	if(len > *mem_size - a) RET_ERRCODE(1, "String does not fit");
	memcpy(&(*memory)[a], s, len);
	return ret;
}

cmd_ret cmd_fopen(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(2);
	u32 name = ARG(0);
	u32 dst  = ARG(1);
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

cmd_ret cmd_fnew(cmd_args args, u8 termin, u8 **memory, u16 *mem_size, u32 *ip) {
	cmd_ret ret = cmd_fopen(args, termin, memory, mem_size, ip);
	if(ret.errorcode) return ret;
	u32 name = ARG(0);
	u32 dst  = ARG(1);
	u32 mark;
	memcpy(&mark, &(*memory)[dst], 4);
	if(mark) return ret;
	mark = createFile((const char*)&(*memory)[name]);
	if(!mark) RET_ERRCODE(2, "Cannot create file");
	memcpy(&(*memory)[dst], &mark, 4);
	return ret;
}

cmd_ret cmd_fread(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 m    = ARG(0);
	u32 part = ARG(1);
	u32 a    = ARG(2);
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

cmd_ret cmd_fwrite(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(3);
	u32 m    = ARG(0);
	u32 part = ARG(1);
	u32 a    = ARG(2);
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

cmd_ret cmd_fsize(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(2);
	u32 m   = ARG(0);
	u32 dst = ARG(1);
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

cmd_ret cmd_fdel(cmd_args args, u8, u8 **memory, u16 *mem_size, u32*) {
	cmd_ret ret;
	NEED(1);
	u32 m = ARG(0);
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

#undef ARG
#undef CHECK_ADDR
#undef NEED

const asm_cmd asmcmds[] = {
	COMMAND(alloc),
	COMMAND(setch),
	COMMAND(setcol),
	COMMAND(in),
	COMMAND(set),
	COMMAND(jmp),
	COMMAND(je),
	COMMAND(jne),
	COMMAND(add),
	COMMAND(sub),
	COMMAND(mul),
	COMMAND(div),
	COMMAND(inc),
	COMMAND(dec),
	COMMAND(putc),
	COMMAND(sets),
	COMMAND(fopen),
	COMMAND(fnew),
	COMMAND(fread),
	COMMAND(fwrite),
	COMMAND(fsize),
	COMMAND(fdel),
};
