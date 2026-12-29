#ifndef RTC_H
#define RTC_H

#include "../hal-time.h"

// Часы на батарейке (CMOS)
datetime rtc_read(void);

// Их память. Регистр и данные идут через два порта, поэтому обмен не прерывается
u8   cmos_read(u8 reg);
void cmos_write(u8 reg, u8 value);

#endif
