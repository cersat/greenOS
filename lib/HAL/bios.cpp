#include "bios.h"
#include "tramp_blob.h"
#include "../../lib/string.h"

extern "C" void bios_call(void);
void idt_init(void);

#define BCB_CMD    (*(volatile u8*)0x500A)
#define BCB_DRIVE  (*(volatile u8*)0x500B)
#define BCB_AH     (*(volatile u8*)0x500C)
#define BCB_CF     (*(volatile u8*)0x500D)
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

// Вызов INT13h. idt_init возвращает PIC и прерывания после BIOS
static int int13(u8 cmd) {
	BCB_CMD = cmd;
	BCB_DRIVE = BOOTDRV;
	bios_call();
	idt_init();
	return BCB_CF ? (BCB_AH ? BCB_AH : 0xFF) : 0;
}

static u8 bios_probe(void) {
	/* копируем трамплин в фиксированный физический адрес 0x2000 */
	memcpy((void*)0x2000, tramp_bin, tramp_bin_len);
	return 1;
}

static int bios_read(u8, u32 lba, void *buf) {
	cli();
	dap_set(1, lba);
	int err = int13(0x42);
	if(!err) memcpy(buf, BOUNCE, 512);
	return err;
}

static int bios_write(u8, u32 lba, const void *buf) {
	cli();
	memcpy(BOUNCE, buf, 512);
	dap_set(1, lba);
	return int13(0x43);
}

static u32 bios_sectors(u8) {
	cli();
	volatile u8 *d = (volatile u8*)0x5010;
	*(volatile u16*)(d+0) = 0x1E;   /* buffer size, BIOS ждёт это поле заполненным */
	for (int i = 2; i < 0x1E; i++) d[i] = 0;
	if(int13(0x48)) return 0;   /* extensions не поддерживаются или ошибка */
	return *(volatile u32*)(d + 0x10);   /* младшие 32 бита total_sectors */
}

const disk_driver bios_driver = {bios_probe, bios_read, bios_write, bios_sectors, nullptr, false};
