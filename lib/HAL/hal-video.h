#ifndef HAL_VIDEO_H
#define HAL_VIDEO_H

#include "../in-out.h"

#define SCREEN_W 80
#define SCREEN_H 25

// Драйвер экрана 80x25. Цвет: младшие 4 бита - буква, старшие - фон
struct video_driver {
	bool (*probe)(void);                    // включить экран, false = не вышло
	void (*set_ch)(u8 x, u8 y, char c);
	char (*get_ch)(u8 x, u8 y);
	void (*set_cl)(u8 x, u8 y, u8 color);
	u8   (*get_cl)(u8 x, u8 y);
	void (*set_cur)(u8 x, u8 y);
};

// Выбирает драйвер. До вызова вывод идёт в текстовый режим
void video_init(void);

// Координаты за экраном игнорируются
void set_ch(u8 x, u8 y, char c);
char get_ch(u8 x, u8 y);
void set_cl(u8 x, u8 y, u8 color);
u8   get_cl(u8 x, u8 y);
void set_cur(u8 x, u8 y);

#endif
