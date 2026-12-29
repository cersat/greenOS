#ifndef HAL_POWER_H
#define HAL_POWER_H

#include "../in-out.h"

// Способ управлять питанием. Вернулся из функции - значит, не сработал. nullptr = не умеет
struct power_driver {
	void (*reboot)(void);
	void (*off)(void);
};

void power_reboot(void) __attribute__((noreturn));

// Сохраняет кеш диска и выключает компьютер. Если вернулась - выключить не получилось,
// а диск уже остановлен: остаётся попросить человека нажать кнопку
void power_off(void);

#endif
