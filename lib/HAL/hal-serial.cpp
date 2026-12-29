#include "hal-serial.h"
#include "serial/com.h"
#include "serial/lpt.h"

// Порядок = приоритет
static const serial_driver *const drivers[] = {&com_driver, &lpt_driver};

static const serial_driver *driver = nullptr;

int serial_init(void) {
	for(const serial_driver *drv : drivers) {
		if(!drv->probe()) continue;
		driver = drv;
		return 0;
	}
	return 1;
}

int serial_put(char c) {
	if(driver && !driver->put(c)) driver = nullptr;
	return !driver;
}
