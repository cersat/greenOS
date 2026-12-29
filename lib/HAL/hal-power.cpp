#include "hal-power.h"
#include "hal-disk.h"
#include "power/ports.h"
#include "power/acpi.h"
#include "power/apm.h"

// Порядок = приоритет
static const power_driver *const drivers[] = {&ports_driver, &acpi_driver, &apm_driver};

void power_reboot(void) {
	cli();
	for(const power_driver *drv : drivers) if(drv->reboot) drv->reboot();
	// Последнее средство: исключение без обработчиков, процессор перезапускается сам
	static const u16 empty_idt[3] = {0, 0, 0};
	for(;;) asm volatile("lidt %0; int3" : : "m"(empty_idt));
}

void power_off(void) {
	disk_off();
	for(const power_driver *drv : drivers) if(drv->off) drv->off();
}
