#include "hal-input.h"
#include "input/ps2.h"

// Порядок = приоритет
static const input_driver *const drivers[] = {&ps2_driver};

static const input_driver *driver = &ps2_driver;
static u8 last;   // последний скан-код

static volatile u8 kbd_buf[256];
static volatile u8 kbd_head = 0;   // куда пишет IRQ
static volatile u8 kbd_tail = 0;   // откуда читает read_key

int input_init(void) {
	for(const input_driver *drv : drivers) {
		if(!drv->probe()) continue;
		driver = drv;
		return 0;
	}
	return 1;
}

int read_raw(void) {
	int code = driver->read();
	if(code >= 0) last = code;
	return code;
}

void wait_raw(void) {
	u8 held = last;
	for(;;) {
		int code = read_raw();
		if(code < 0 || code == held) continue;
		if(!(code & 0x80)) return;
		if(code == (held | 0x80)) held = 0;   // отпустили, теперь годится и она
	}
}

void kbd_irq(void) {
	int code;
	for(u8 i = 0; i < 16 && (code = read_raw()) >= 0; i++) {
		u8 next = kbd_head + 1;
		if(next == kbd_tail) continue;    // буфер полон
		kbd_buf[kbd_head] = code;
		kbd_head = next;
	}
}

int kbd_pop(void) {
	if(kbd_tail == kbd_head) return -1;
	u8 code = kbd_buf[kbd_tail];
	kbd_tail++;
	return code;
}
