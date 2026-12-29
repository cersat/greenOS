#include "pci.h"
#include "../hal-boot.h"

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

u32 pci_memory(const pci_dev &dev) {
	u32 bar = pci_read(dev.bus, dev.slot, dev.func, 0x10);
	if(bar & 1) return 0;   // порты
	u32 high = (bar & 6) == 4 ? pci_read(dev.bus, dev.slot, dev.func, 0x14) : 0;
	return reach(bar & ~0xF, high, 0x10000);
}

void pci_sleep(const pci_dev &dev) {
	if(!(pci_read(dev.bus, dev.slot, dev.func, 0x04) & 1 << 20)) return;   // нет списка возможностей
	u8 at = pci_read(dev.bus, dev.slot, dev.func, 0x34) & 0xFC;
	for(u8 i = 0; at && i < 48; i++) {
		u32 head = pci_read(dev.bus, dev.slot, dev.func, at);
		if((head & 0xFF) == 1) {   // управление питанием
			u32 state = pci_read(dev.bus, dev.slot, dev.func, at + 4);
			pci_write(dev.bus, dev.slot, dev.func, at + 4, (state & ~0x100) | 0x8003);   // и не будить компьютер
			return;
		}
		at = head >> 8 & 0xFC;
	}
}
