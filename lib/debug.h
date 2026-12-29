#ifndef DEBUG_H
#define DEBUG_H

#include "in-out.h"

int ser_init(void);            // 0 = порт есть, 1 = некуда писать, отладки не будет
void ser_putc(char c);
void ser_puts(const char *s);
void ser_putd(u64 d);
u8 ser_pending(void);          // в буфере есть несброшенные данные
void ser_flush(u8 terminal);   // поставить сисколл сброса в очередь
void ser_flush_now(void);      // сбросить буфер в порт прямо сейчас (паника, сисколл)

#endif