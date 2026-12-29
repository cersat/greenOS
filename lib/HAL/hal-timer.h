#ifndef HAL_TIMER_H
#define HAL_TIMER_H

#include "../in-out.h"

#define TIMER_HZ   100   // прерываний таймера в секунду
#define TIMER_MAX  16    // сколько таймеров может работать сразу

void timer_init(void);

// Время с запуска. Работает и при выключенных прерываниях, но тогда спрашивать надо чаще,
// чем раз в 50 мс. millis() через 49 дней начинает с нуля, поэтому сравнивать надо
// разностью: millis() - start >= ms
u32 millis(void);
u32 seconds(void);

// Вызвать func(arg) через ms миллисекунд / вызывать каждые ms. Точность - один тик, 10 мс.
// Возвращает номер таймера или -1, если свободных нет.
// func работает внутри прерывания: коротко, без диска, кучи и ожидания клавиш. Если нужно
// что-то большое, пусть поставит сисколл через make_syscall
int  timer_after(u32 ms, void (*func)(void *arg), void *arg = nullptr);
int  timer_every(u32 ms, void (*func)(void *arg), void *arg = nullptr);
void timer_stop(int id);

// Кого звать в конце каждого тика - переключатель потоков
void timer_on_tick(void (*func)(void));

// Прерывание таймера, после EOI
void timer_irq(void);

// Для драйверов: отсчёт времени и пауза без переключения потоков
struct hal_timer {
	u32 start, ms;
};
hal_timer timer_ms(u32 ms);
bool timer_done(const hal_timer &t);
void pause_ms(u32 ms);

#endif
