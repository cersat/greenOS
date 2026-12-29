#include "glyphs.h"
#include "font.h"

static u8  cells[SCREEN_W * SCREEN_H][2];   // буква и цвет: по точкам их обратно не узнать
static u16 cursor = 0;
static paint_cell paint;

void glyphs_start(paint_cell p) {
	paint = p;
}

static void draw(u16 pos) {
	const u8 *glyph = &font[cells[pos][0] * FONT_H];
	u8 rows[FONT_H];
	for(u8 i = 0; i < FONT_H; i++) rows[i] = pos == cursor && i >= FONT_H - 2 ? 0xFF : glyph[i];
	paint(pos % SCREEN_W, pos / SCREEN_W, rows, cells[pos][1]);
}

// Рисовать долго, поэтому то, что не изменилось, пропускаем
static void set(u8 x, u8 y, u8 part, u8 value) {
	u16 pos = y * SCREEN_W + x;
	if(cells[pos][part] == value) return;
	cells[pos][part] = value;
	draw(pos);
}

void glyphs_set_ch(u8 x, u8 y, char c) {
	set(x, y, 0, c);
}

char glyphs_get_ch(u8 x, u8 y) {
	return cells[y * SCREEN_W + x][0];
}

void glyphs_set_cl(u8 x, u8 y, u8 color) {
	set(x, y, 1, color);
}

u8 glyphs_get_cl(u8 x, u8 y) {
	return cells[y * SCREEN_W + x][1];
}

void glyphs_set_cur(u8 x, u8 y) {
	u16 old = cursor;
	cursor = y * SCREEN_W + x;
	draw(old);
	draw(cursor);
}
