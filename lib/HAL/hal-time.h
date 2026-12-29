#ifndef HAL_TIME_H
#define HAL_TIME_H

#include "../in-out.h"

struct datetime {
	u16 year;
	u8  month, day;              // с единицы
	u8  hour, minute, second;
};

// Дата и время с поправкой на часовой пояс (в часах, может быть отрицательной):
// день, месяц и год переходят сами
datetime time_now(s8 utc = 0);

// Секунды с 01.01.1970 по UTC
u32 time_unix(void);

// Перевод туда и обратно
u32 time_pack(const datetime &t);
datetime time_unpack(u32 stamp);

#endif
