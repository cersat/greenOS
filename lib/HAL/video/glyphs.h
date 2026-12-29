#ifndef GLYPHS_H
#define GLYPHS_H

#include "../hal-video.h"

// Буквы для графических драйверов: содержимое экрана и курсор. Драйвер
// включает режим и умеет рисовать одну клетку, остальное здесь

#define FONT_W 8
#define FONT_H 16
#define TEXT_W (SCREEN_W * FONT_W)
#define TEXT_H (SCREEN_H * FONT_H)

// rows - FONT_H строк по 8 точек, 1 = цвет буквы, 0 = цвет фона
typedef void (*paint_cell)(u8 x, u8 y, const u8 *rows, u8 color);

// Режим включён, дальше рисовать через paint
void glyphs_start(paint_cell paint);

void glyphs_set_ch(u8 x, u8 y, char c);
char glyphs_get_ch(u8 x, u8 y);
void glyphs_set_cl(u8 x, u8 y, u8 color);
u8   glyphs_get_cl(u8 x, u8 y);
void glyphs_set_cur(u8 x, u8 y);

#endif
