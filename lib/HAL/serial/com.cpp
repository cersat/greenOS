#include "com.h"

#define R_DATA  0
#define R_IRQ   1
#define R_FIFO  2
#define R_LINE  3
#define R_MODEM 4
#define R_STATE 5
#define STATE_GOT   0x01
#define STATE_EMPTY 0x20

static u16 io;

static bool wait_state(u8 bit) {
	for(u32 i = 0; i < 100000; i++) if(inb(io + R_STATE) & bit) return true;
	return false;
}

static bool com_put(char c) {
	if(!wait_state(STATE_EMPTY)) return false;
	outb(io + R_DATA, c);
	return true;
}

static bool com_probe(void) {
	static const u16 ports[] = {0x3F8, 0x2F8};
	for(u16 port : ports) {
		io = port;
		if(inb(io + R_STATE) == 0xFF) continue;   // пусто
		outb(io + R_IRQ, 0x00);
		outb(io + R_LINE, 0x80);                  // дальше делитель скорости
		outb(io + R_DATA, 0x03);
		outb(io + R_IRQ, 0x00);
		outb(io + R_LINE, 0x03);                  // 8 бит, 1 стоповый
		outb(io + R_FIFO, 0xC7);
		outb(io + R_MODEM, 0x1E);                 // порт замкнут сам на себя: что послали, то и придёт
		bool alive = com_put(0x55) && wait_state(STATE_GOT) && inb(io + R_DATA) == 0x55;
		outb(io + R_MODEM, 0x0B);
		if(alive) return true;
	}
	return false;
}

const serial_driver com_driver = {com_probe, com_put};
