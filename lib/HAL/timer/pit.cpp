#include "pit.h"

void pit_init(u32 hz) {
	u16 period = PIT_HZ / hz;
	outb(0x43, 0x34);                   // канал 0, режим 2
	outb(0x40, period);
	outb(0x40, period >> 8);

	outb(0x61, (inb(0x61) & ~2) | 1);   // канал 2: счёт включить, динамик выключить
	outb(0x43, 0xB4);                   // режим 2, период 65536
	outb(0x42, 0);
	outb(0x42, 0);
}

u16 pit_read(void) {
	outb(0x43, 0x80);                   // защёлкнуть канал 2
	u8 low = inb(0x42);
	return low | inb(0x42) << 8;
}
