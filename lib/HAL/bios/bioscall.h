#ifndef BIOSCALL_H
#define BIOSCALL_H

#include "../../in-out.h"

// Порядок полей - как в команде popa
struct bios_regs {
	u16 di, si, bp, unused, bx, dx, cx, ax, es;
};

// Вызывает прерывание BIOS через трамплин, ответ кладёт обратно в r. true = BIOS сообщил
// об ошибке (CF). Буферы для BIOS должны лежать в первом мегабайте
bool bios_int(u8 number, bios_regs &r);

#endif
