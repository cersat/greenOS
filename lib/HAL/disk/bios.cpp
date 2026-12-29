#include "bios.h"
#include "common.h"
#include "../bios/bioscall.h"
#include "../hal-boot.h"
#include "../../string.h"

#define BOOTDRV    (*(volatile u8*)0x0500)
#define BOUNCE     ((volatile u8*)0x6000)

static void dap_set(u16 cnt, u32 lba) {
    volatile u8 *d = (volatile u8*)0x5010;
    d[0] = 0x10; d[1] = 0;
    *(volatile u16*)(d+2) = cnt;
    *(volatile u16*)(d+4) = 0x0000;   /* offset буфера (BOUNCE) */
    *(volatile u16*)(d+6) = 0x0600;   /* сегмент буфера: 0x0600:0x0000 = 0x6000 */
    *(volatile u32*)(d+8) = lba;
    *(volatile u32*)(d+12) = 0;
}

static int int13(u8 cmd) {
	bios_regs r = {};
	r.ax = cmd << 8;
	r.dx = BOOTDRV;
	r.si = 0x5010;
	bool failed = bios_int(0x13, r);
	return failed ? (r.ax >> 8 ? r.ax >> 8 : 0xFF) : 0;
}

static u8 bios_probe(void) {
	return !boot_uefi();
}

static int bios_read(u8, u32 lba, void *buf) {
	u32 flags = irq_off();
	dap_set(1, lba);
	int err = int13(0x42);
	if(!err) memcpy(buf, BOUNCE, 512);
	irq_back(flags);
	return err;
}

static int bios_write(u8, u32 lba, const void *buf) {
	u32 flags = irq_off();
	memcpy(BOUNCE, buf, 512);
	dap_set(1, lba);
	int err = int13(0x43);
	irq_back(flags);
	return err;
}

static u32 bios_sectors(u8) {
	u32 flags = irq_off();
	volatile u8 *d = (volatile u8*)0x5010;
	*(volatile u16*)(d+0) = 0x1E;   /* buffer size, BIOS ждёт это поле заполненным */
	for (int i = 2; i < 0x1E; i++) d[i] = 0;
	/* младшие 32 бита total_sectors, 0 = extensions не поддерживаются или ошибка */
	u32 total = int13(0x48) ? 0 : *(volatile u32*)(d + 0x10);
	irq_back(flags);
	return total;
}

const disk_driver bios_driver = {bios_probe, bios_read, bios_write, bios_sectors, nullptr, nullptr, false};
