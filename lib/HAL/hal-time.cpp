#include "hal-time.h"
#include "time/rtc.h"

static const u8 month_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

static u8 days_in(u16 year, u8 month) {
	return month_days[month - 1] + (month == 2 && year % 4 == 0);   // до 2100 года этого хватает
}

u32 time_pack(const datetime &t) {
	u32 days = t.day - 1;
	for(u16 y = 1970; y < t.year; y++) days += y % 4 ? 365 : 366;
	for(u8 m = 1; m < t.month; m++) days += days_in(t.year, m);
	return ((days * 24 + t.hour) * 60 + t.minute) * 60 + t.second;
}

datetime time_unpack(u32 stamp) {
	datetime t = {1970, 1, 1, (u8)(stamp / 3600 % 24), (u8)(stamp / 60 % 60), (u8)(stamp % 60)};
	u32 days = stamp / 86400;
	for(; days >= (t.year % 4 ? 365u : 366u); t.year++) days -= t.year % 4 ? 365 : 366;
	for(; days >= days_in(t.year, t.month); t.month++) days -= days_in(t.year, t.month);
	t.day = days + 1;
	return t;
}

u32 time_unix(void) {
	return time_pack(rtc_read());
}

datetime time_now(s8 utc) {
	return time_unpack(time_unix() + utc * 3600);
}
