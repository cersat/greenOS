#include "hal.h"
#include "ata.h"
#include "ahci.h"
#include "usb.h"
#include "bios.h"
#include "common.h"

#define KERNEL_ADDR 0x10000   // куда boot.asm кладёт ядро
#define KERNEL_LBA  1         // откуда он его берёт

// Порядок = приоритет. bios - запасной: через INT13h видно и то, чему нет своего драйвера
static const disk_driver *const drivers[] = {&ata_driver, &ahci_driver, &usb_driver, &bios_driver};

static const disk_driver *driver = nullptr;
static u8 disk = 0;

// Загрузочный диск узнаём по первому сектору ядра: он уже лежит в памяти.
// Иначе при загрузке с флешки ОС полезла бы писать на чужой жёсткий диск.
static bool is_boot_disk(const disk_driver *drv, u8 n) {
	u8 buf[512];
	if(drv->read(n, KERNEL_LBA, buf)) return false;
	const u8 *kernel = (const u8*)KERNEL_ADDR;
	for(u32 i = 0; i < sizeof(buf); i++) if(buf[i] != kernel[i]) return false;
	return true;
}

// Метка "с этим ядром попытка уже была", чтобы неудачный драйвер не лишил нас загрузки
// через BIOS. Лежит в будильнике часов: он переживает перезагрузку и никому не нужен
static u8 cmos(u8 reg) {
	outb(0x70, reg);
	return inb(0x71);
}

static u8 kernel_mark(void) {
	u8 sum = 0;
	for(u32 i = 0; i < 0x8000; i++) sum = sum * 31 + ((const u8*)KERNEL_ADDR)[i];
	return sum;
}

static bool attempt_failed(void) {
	u8 mark = kernel_mark();
	return cmos(1) == mark && cmos(3) == (mark ^ 0xA5);
}

static void attempt_mark(bool set) {
	u8 mark = kernel_mark();
	outb(0x70, 1);
	outb(0x71, set ? mark : 0);
	outb(0x70, 3);
	outb(0x71, set ? mark ^ 0xA5 : 0);
}

int disk_init(void) {
	for(const disk_driver *drv : drivers) {
		if(drv->one_way) {
			if(attempt_failed()) continue;
			attempt_mark(true);
		}
		u8 count = drv->probe();
		for(u8 n = 0; n < count; n++) {
			if(!is_boot_disk(drv, n)) continue;
			driver = drv;
			disk = n;
			if(drv->one_way) attempt_mark(false);
			return 0;
		}
		if(drv->release) drv->release();
		if(drv->one_way) attempt_mark(false);
	}
	return 1;
}

int disk_read_lba(u32 lba, void *buf) {
	return driver ? driver->read(disk, lba, buf) : 1;
}

int disk_write_lba(u32 lba, const void *buf) {
	return driver ? driver->write(disk, lba, buf) : 1;
}

u32 disk_get_total_sectors(void) {
	return driver ? driver->sectors(disk) : 0;
}
