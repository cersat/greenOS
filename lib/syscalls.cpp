#include "syscalls.h"
#include "debug.h"
#include "video.h"
#include "HAL/hal-power.h"

#define SYSCALL_QUEUE 64   // степень двойки

static syscall queue[SYSCALL_QUEUE];
static volatile u32 q_head;   // сюда пишут make_syscall (любой поток)
static volatile u32 q_tail;   // отсюда читает syscalls_run (только kidle)

// ---------------------------------------------------------------------------
// Сами системные вызовы
// ---------------------------------------------------------------------------

static void sys_serial_flush(u8 *, u8, u8) {
	ser_flush_now();
}

static void sys_log(u8 *arguments, u8 terminal, u8) {
	if(arguments) terminals[terminal].write_string((const char *)arguments);
}

static const u8 terminal_numbers[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};

u8 *terminal_arg(u8 n) {
	return n > 9 ? nullptr : (u8 *)&terminal_numbers[n];
}

static void sys_switch_terminal(u8 *arguments, u8, u8) {
	if(!arguments || *arguments > 9) return;
	termin = *arguments;
	terminals[termin].draw_screen();
	terminals[termin].move_cursor();
}

static void sys_reboot(u8 *, u8, u8) {
	power_reboot();
}

static void sys_shutdown(u8 *, u8, u8) {
	power_off();
	terminals[termin].clear_screen();
	terminals[termin].write_string("It is now safe to turn off your computer");
	for(;;) asm volatile("cli; hlt");
}

// Порядок строго как в enum из syscalls.h
static const syscall_f syscalls_f[SYSCALL_COUNT] = {
	{sys_serial_flush},
	{sys_log},
	{sys_switch_terminal},
	{sys_reboot},
	{sys_shutdown},
};

// ---------------------------------------------------------------------------
// Очередь
// ---------------------------------------------------------------------------

u8 make_syscall(syscall call) {
	if(call.number >= SYSCALL_COUNT || call.terminal > 9) return 1;
	u32 flags = irq_save();
	if(q_head - q_tail >= SYSCALL_QUEUE) {
		irq_restore(flags);
		return 1;
	}
	queue[q_head % SYSCALL_QUEUE] = call;
	q_head++;
	irq_restore(flags);
	return 0;
}

void syscalls_run(void) {
	// Берём только то, что уже лежит в очереди: вызов, который сам ставит
	// новые вызовы, не задержит kidle бесконечно.
	u32 flags = irq_save();
	u32 n = q_head - q_tail;
	irq_restore(flags);

	while(n--) {
		flags = irq_save();
		syscall call = queue[q_tail % SYSCALL_QUEUE];
		q_tail++;
		irq_restore(flags);
		syscalls_f[call.number].function(call.arguments, call.terminal, call.thread);
	}
}
