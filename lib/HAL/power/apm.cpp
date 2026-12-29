#include "apm.h"
#include "../hal-boot.h"
#include "../hal-timer.h"
#include "../bios/bioscall.h"

static bool apm(u16 ax, u16 bx, u16 cx) {
	bios_regs r = {};
	r.ax = ax;
	r.bx = bx;
	r.cx = cx;
	return !bios_int(0x15, r);
}

static void apm_off(void) {
	if(boot_uefi() || !apm(0x5300, 0, 0)) return;   // APM нет
	apm(0x5301, 0, 0);        // подключиться
	apm(0x530E, 0, 0x0102);   // мы знаем версию 1.2, без этого выключать не станет
	apm(0x5307, 1, 3);        // все устройства выключить
	pause_ms(2000);
}

const power_driver apm_driver = {nullptr, apm_off};
