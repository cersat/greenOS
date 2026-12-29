#include "text.h"

static volatile u8 *vga = (volatile u8*)0xB8000;   // буква, цвет, буква, цвет...
static u16 crtc = 0x3D4;                           // порт контроллера экрана

static volatile u8 *cell(u8 x, u8 y) {
	return &vga[(y * SCREEN_W + x) * 2];
}

static bool text_probe(void) {
	if(!(inb(0x3CC) & 1)) {   // карта сама говорит, что она монохромная
		vga = (volatile u8*)0xB0000;
		crtc = 0x3B4;
	}
	return true;
}

static void text_set_ch(u8 x, u8 y, char c) {
	cell(x, y)[0] = c;
}

static char text_get_ch(u8 x, u8 y) {
	return cell(x, y)[0];
}

static void text_set_cl(u8 x, u8 y, u8 color) {
	cell(x, y)[1] = color;
}

static u8 text_get_cl(u8 x, u8 y) {
	return cell(x, y)[1];
}

static void text_set_cur(u8 x, u8 y) {
	u16 pos = y * SCREEN_W + x;
	outb(crtc, 0x0F);
	outb(crtc + 1, pos);
	outb(crtc, 0x0E);
	outb(crtc + 1, pos >> 8);
}

const video_driver text_driver = {text_probe, text_set_ch, text_get_ch, text_set_cl, text_get_cl, text_set_cur};
