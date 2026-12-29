#ifndef HAL_SERIAL_H
#define HAL_SERIAL_H

#include "../in-out.h"

// Драйвер порта для отладки
struct serial_driver {
	bool (*probe)(void);    // найти и включить порт, false = такого нет
	bool (*put)(char c);    // false = порт не отвечает
};

// Сначала COM, потом LPT. 0 = порт есть, 1 = нет никакого, отладке не бывать
int serial_init(void);
// 0 = символ ушёл, 1 = порта нет или он перестал отвечать (дальше его уже не ждём)
int serial_put(char c);

#endif
