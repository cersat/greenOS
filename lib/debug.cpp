#include "debug.h"
#include "syscalls.h"

#define SER_PORT 0x3F8
#define SER_BUF  4096   // степень двойки

static u8 ser_ready = 0;
void ser_init(void) {
	if(!ser_ready){
		outb(SER_PORT+1,0x00); outb(SER_PORT+3,0x80); outb(SER_PORT+0,0x03);
		outb(SER_PORT+1,0x00); outb(SER_PORT+3,0x03); outb(SER_PORT+2,0xC7); outb(SER_PORT+4,0x0B);
		ser_ready = 1;
	}
}

static u8 ser_buf[SER_BUF];
static volatile u32 ser_head;        // пишут ser_putc* (любой поток, обработчики)
static volatile u32 ser_tail;        // читает ser_flush_now (только сисколл/паника)
static volatile u8 flush_queued;     // сисколл сброса уже стоит в очереди
static u8 ser_dead;                  // порт не отвечает - дальше просто выбрасываем данные

// Один символ в реальный порт. Если передатчик не освободился за разумное время
// (порта нет, например на железе без COM) - помечаем порт мёртвым, а не виснем.
static void real_ser_putc(char c) {
	for(u32 i = 0; i < 100000; i++) {
		if(inb(SER_PORT + 5) & 0x20) {
			outb(SER_PORT, (u8)c);
			return;
		}
	}
	ser_dead = 1;
}

void ser_putc(char c) {
	u32 flags = irq_save();
	if(ser_head - ser_tail < SER_BUF) ser_buf[ser_head++ & (SER_BUF - 1)] = c;
	irq_restore(flags);
}

void ser_puts(const char *s) {
	while(*s) ser_putc(*s++);
}

void ser_putd(u64 d) {
	char digits[20];
	int n = 0;
	do {
		digits[n++] = (d % 10) + '0';
		d /= 10;
	} while(d);
	while(n) ser_putc(digits[--n]);
}

u8 ser_pending(void) {
	return ser_head != ser_tail;
}

// Прямой сброс буфера в порт. Для паники и для сисколла SYS_SERIAL_FLUSH.
void ser_flush_now(void) {
	flush_queued = 0;
	while(ser_tail != ser_head) {
		if(!ser_dead) real_ser_putc(ser_buf[ser_tail & (SER_BUF - 1)]);
		ser_tail++;
	}
}

// Поставить сброс в очередь сисколлов (выполнится в kidle).
void ser_flush(u8 terminal) {
	if(flush_queued || !ser_pending()) return;
	flush_queued = 1;
	syscall call = {SYS_SERIAL_FLUSH, terminal, 0, nullptr};
	if(make_syscall(call)) flush_queued = 0;   // очередь полна - попробуем в следующий раз
}

u8 if_debug(void) {
#ifdef DEBUG
	return true;
#else
	return false;
#endif
}