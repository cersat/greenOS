#include "ps2.h"
#include "../hal-boot.h"
#include "../../syscalls.h"

#define DATA   0x60
#define STATUS 0x64
#define ST_FULL  0x01   // есть что читать
#define ST_BUSY  0x02   // контроллер ещё не забрал прошлое
#define ST_MOUSE 0x20   // байт от мыши

static int ps2_read(void) {
	u8 status = inb(STATUS);
	if(!(status & ST_FULL) || status == 0xFF) return -1;
	u8 code = inb(DATA);
	return status & ST_MOUSE ? -1 : code;
}

static void send(u16 port, u8 value) {
	for(u32 i = 0; i < 100000 && inb(STATUS) & ST_BUSY; i++);
	outb(port, value);
}

static void command(u8 value) {
	send(DATA, value);
	for(u32 i = 0; i < 100000 && !(inb(STATUS) & ST_FULL); i++);
	inb(DATA);              // ответ
}

static bool ps2_probe(void) {
	if(inb(STATUS) == 0xFF) return false;   // контроллера нет
	if(!boot_uefi()) return true;           // BIOS уже всё настроил

	u32 flags = irq_save();
	send(STATUS, 0xAD);     // молчать, пока настраиваем
	for(u8 i = 0; i < 16 && inb(STATUS) & ST_FULL; i++) inb(DATA);
	send(STATUS, 0x60);
	send(DATA, 0x65);       // IRQ1, перевод в набор 1, без мыши
	command(0xF6);          // настройки по умолчанию
	command(0xF4);          // включить
	irq_restore(flags);
	return true;
}

const input_driver ps2_driver = {ps2_probe, ps2_read};
