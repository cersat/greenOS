#include "ports.h"
#include "../hal-timer.h"

static void ports_reboot(void) {
	for(u32 i = 0; i < 100000 && inb(0x64) & 2; i++);   // контроллер ещё не забрал прошлое
	outb(0x64, 0xFE);
	pause_ms(100);
	outb(0xCF9, 0x02);   // чипсет: вид сброса, потом сам сброс
	outb(0xCF9, 0x06);
	pause_ms(100);
}

const power_driver ports_driver = {ports_reboot, nullptr};
