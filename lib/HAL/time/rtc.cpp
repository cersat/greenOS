#include "rtc.h"
#include "../../string.h"
#include "../../syscalls.h"

#define REG_A 0x0A
#define REG_B 0x0B
#define A_UPDATING 0x80
#define B_24H      0x02
#define B_BINARY   0x04

u8 cmos_read(u8 reg) {
	u32 flags = irq_save();
	outb(0x70, reg);
	u8 value = inb(0x71);
	irq_restore(flags);
	return value;
}

void cmos_write(u8 reg, u8 value) {
	u32 flags = irq_save();
	outb(0x70, reg);
	outb(0x71, value);
	irq_restore(flags);
}

static void read_all(u8 *raw) {
	static const u8 regs[6] = {0x00, 0x02, 0x04, 0x07, 0x08, 0x09};   // сек, мин, часы, день, месяц, год
	for(u32 i = 0; i < 100000 && cmos_read(REG_A) & A_UPDATING; i++);
	for(u8 i = 0; i < 6; i++) raw[i] = cmos_read(regs[i]);
}

datetime rtc_read(void) {
	// Часы могли перевестись посреди чтения: ждём, пока два раза подряд выйдет одно и то же
	u8 raw[6], again[6];
	read_all(raw);
	for(u8 i = 0; i < 5; i++) {
		read_all(again);
		if(!memcmp(raw, again, 6)) break;
		memcpy(raw, again, 6);
	}

	u8 mode = cmos_read(REG_B);
	bool pm = !(mode & B_24H) && raw[2] & 0x80;
	if(!(mode & B_24H)) raw[2] &= 0x7F;
	if(!(mode & B_BINARY)) for(u8 &b : raw) b = (b & 0x0F) + (b >> 4) * 10;
	if(!(mode & B_24H)) raw[2] = raw[2] % 12 + (pm ? 12 : 0);

	// Севшая батарейка может дать что угодно
	if(raw[4] < 1 || raw[4] > 12) raw[4] = 1;
	if(raw[3] < 1 || raw[3] > 31) raw[3] = 1;
	return {(u16)(2000 + raw[5]), raw[4], raw[3], raw[2], raw[1], raw[0]};
}
