#include "hal-video.h"
#include "video/framebuffer.h"
#include "video/vga.h"
#include "video/text.h"

// Порядок = приоритет
static const video_driver *const drivers[] = {&framebuffer_driver, &vga_driver, &text_driver};

static const video_driver *driver = &text_driver;

static bool on_screen(u8 x, u8 y) {
	return x < SCREEN_W && y < SCREEN_H;
}

void video_init(void) {
	for(const video_driver *drv : drivers) {
		if(!drv->probe()) continue;
		driver = drv;
		return;
	}
}

void set_ch(u8 x, u8 y, char c) {
	if(on_screen(x, y)) driver->set_ch(x, y, c);
}

char get_ch(u8 x, u8 y) {
	return on_screen(x, y) ? driver->get_ch(x, y) : 0;
}

void set_cl(u8 x, u8 y, u8 color) {
	if(on_screen(x, y)) driver->set_cl(x, y, color);
}

u8 get_cl(u8 x, u8 y) {
	return on_screen(x, y) ? driver->get_cl(x, y) : 0;
}

void set_cur(u8 x, u8 y) {
	if(on_screen(x, y)) driver->set_cur(x, y);
}
