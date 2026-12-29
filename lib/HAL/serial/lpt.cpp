#include "lpt.h"

#define R_DATA    0
#define R_STATUS  1
#define R_CONTROL 2
#define ST_READY  0x80

static u16 io;

static bool lpt_probe(void) {
	static const u16 ports[] = {0x378, 0x278, 0x3BC};
	for(u16 port : ports) {
		io = port;
		outb(io + R_CONTROL, 0x0C);   // передача, без прерываний, устройство выбрано
		outb(io + R_DATA, 0x55);
		if(inb(io + R_DATA) != 0x55) continue;
		outb(io + R_DATA, 0xAA);
		if(inb(io + R_DATA) == 0xAA) return true;
	}
	return false;
}

static bool lpt_put(char c) {
	for(u32 i = 0; !(inb(io + R_STATUS) & ST_READY); i++) if(i == 100000) return false;
	outb(io + R_DATA, c);
	inb(io + R_STATUS);               // данные должны постоять до строба
	outb(io + R_CONTROL, 0x0D);       // строб
	inb(io + R_STATUS);
	outb(io + R_CONTROL, 0x0C);
	return true;
}

const serial_driver lpt_driver = {lpt_probe, lpt_put};
