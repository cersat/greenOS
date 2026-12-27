#include "common.h"

void pci_each(u16 cls, void (*found)(const pci_dev &dev)) {
	for(u16 bus = 0; bus < 256; bus++)
	for(u8 slot = 0; slot < 32; slot++) {
		if(pci_read(bus, slot, 0, 0) == 0xFFFFFFFF) continue;
		u8 funcs = pci_read(bus, slot, 0, 0x0C) & 0x800000 ? 8 : 1;
		for(u8 func = 0; func < funcs; func++) {
			u32 reg = pci_read(bus, slot, func, 0x08);
			if(reg >> 16 == cls) found({bus, slot, func, (u8)(reg >> 8)});
		}
	}
}

u32 ata_id_sectors(const u16 *id) {
	if(!(id[83] & (1 << 10))) return id[60] | ((u32)id[61] << 16);   // нет LBA48
	if(id[102] || id[103]) return U32_MAX;                            // больше 2 ТБ в u32 не влезает
	return id[100] | ((u32)id[101] << 16);
}

static u16 pit_read(void) {
	outb(0x43, 0x80);   // защёлкнуть канал 2
	u8 low = inb(0x42);
	return low | (inb(0x42) << 8);
}

hal_timer timer_ms(u32 ms) {
	static bool started = false;
	if(!started) {
		outb(0x61, (inb(0x61) & ~2) | 1);   // счёт включить, динамик выключить
		outb(0x43, 0xB4);                   // канал 2, режим 2, период 65536
		outb(0x42, 0);
		outb(0x42, 0);
		started = true;
	}
	return {ms * 1194, pit_read(), 0};
}

bool timer_done(hal_timer &t) {
	u16 now = pit_read();
	u16 ticks = t.last - now;   // счётчик идёт вниз
	t.last = now;
	if(ticks) t.stuck = 0;
	else if(++t.stuck == 1000) {   // канал мёртвый: считаем сами, чтобы не зависнуть
		t.stuck = 0;
		ticks = 1000;
	}
	t.left = t.left > ticks ? t.left - ticks : 0;
	return !t.left;
}

void pause_ms(u32 ms) {
	hal_timer t = timer_ms(ms);
	while(!timer_done(t));
}
