#include "hal-timer.h"
#include "timer/pit.h"
#include "../syscalls.h"

static u64 now;              // миллисекунды с запуска
static u32 rest;             // тысячные доли тиков PIT, ещё не набравшие миллисекунду
static u16 last, stuck;
static bool moved;

struct soft_timer {
	void (*func)(void *arg);   // nullptr = место свободно
	void *arg;
	u32 next, period;          // period 0 = один раз
};
static soft_timer timers[TIMER_MAX];
static void (*tick)(void);

void timer_init(void) {
	pit_init(TIMER_HZ);
	last = pit_read();
	now = 0;
}

static u64 update(void) {
	u32 flags = irq_save();
	u16 count = pit_read(), ticks = last - count;
	last = count;
	if(ticks) {
		moved = true;
		stuck = 0;
	} else if(++stuck == 1000) {   // канал мёртвый: считаем сами, чтобы пауза не стала вечной
		stuck = 0;
		ticks = 1000;
	}
	rest += ticks * 1000;
	now += rest / PIT_HZ;
	rest %= PIT_HZ;
	u64 result = now;
	irq_restore(flags);
	return result;
}

u32 millis(void) {
	return update();
}

u32 seconds(void) {
	return update() / 1000;
}

static int add(u32 ms, u32 period, void (*func)(void *arg), void *arg) {
	if(!func) return -1;
	u32 next = millis() + ms;
	u32 flags = irq_save();
	int id = 0;
	while(id < TIMER_MAX && timers[id].func) id++;
	if(id < TIMER_MAX) timers[id] = {func, arg, next, period};
	else id = -1;
	irq_restore(flags);
	return id;
}

int timer_after(u32 ms, void (*func)(void *arg), void *arg) {
	return add(ms, 0, func, arg);
}

int timer_every(u32 ms, void (*func)(void *arg), void *arg) {
	return ms ? add(ms, ms, func, arg) : -1;
}

void timer_stop(int id) {
	if(id >= 0 && id < TIMER_MAX) timers[id].func = nullptr;
}

void timer_on_tick(void (*func)(void)) {
	tick = func;
}

void timer_irq(void) {
	u32 time = millis();
	if(!moved) now += 1000 / TIMER_HZ;   // канал 2 стоит, остаётся считать прерывания
	moved = false;

	for(soft_timer &t : timers) {
		if(!t.func || (s32)(time - t.next) < 0) continue;
		void (*func)(void *arg) = t.func;
		void *arg = t.arg;
		t.next += t.period;
		if((s32)(time - t.next) >= 0) t.next = time + t.period;   // опоздали - пропущенное не догоняем
		if(!t.period) t.func = nullptr;                           // до вызова: func может завести новый
		func(arg);
	}
	if(tick) tick();   // последним: отсюда можно уйти в другой поток
}

hal_timer timer_ms(u32 ms) {
	return {millis(), ms};
}

bool timer_done(const hal_timer &t) {
	return millis() - t.start > t.ms;
}

void pause_ms(u32 ms) {
	hal_timer t = timer_ms(ms);
	while(!timer_done(t));
}
