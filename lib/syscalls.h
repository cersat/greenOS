#ifndef SYSCALLS_H
#define SYSCALLS_H

#include "in-out.h"

// Системный вызов создаётся make_syscall(), ставится в очередь и выполняется
// позже - из kidle() через syscalls_run(). Номер вызова - индекс в таблице
// syscalls_f (lib/syscalls.cpp).
enum {
	SYS_SERIAL_FLUSH = 0,   // слить буфер serial в реальный порт (аргументы не нужны)
	SYS_LOG,                // arguments - строка (с нулём), выводится в терминал вызывающего
	SYS_SWITCH_TERMINAL,    // arguments[0] - номер терминала 0..9, на который переключиться
	SYS_REBOOT,             // перезагрузка
	SYS_SHUTDOWN,           // выключение
	SYSCALL_COUNT
};

struct syscall {
	u8 number;       // SYS_*
	u8 terminal;     // 0..9: информация о вызове - из какого терминала он сделан (не аргумент)
	u8 thread;       // информация о вызове - из какого потока
	u8 *arguments;   // аргументы вызова; может быть nullptr; должны жить до выполнения вызова
};

struct syscall_f {
	void (*function) (u8 *arguments, u8 terminal, u8 thread);
};

// 0 - поставлен в очередь, 1 - неверный номер/терминал или очередь полна
u8 make_syscall(syscall call);

// Готовые указатели для аргумента-номера терминала (живут вечно, в отличие от
// локальной переменной): syscall{SYS_SWITCH_TERMINAL, from, thr, terminal_arg(n)}.
// n > 9 даст nullptr, и make_syscall такой вызов не отвергнет, а сам вызов проигнорирует его.
u8 *terminal_arg(u8 n);

// Выполнить все накопленные вызовы. Вызывает kidle().
void syscalls_run(void);

// Выключить прерывания и вернуть прежний EFLAGS / вернуть его обратно.
// Нужны для структур, которые трогают и потоки, и обработчики прерываний.
static inline u32 irq_save(void) {
	u32 flags;
	asm volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
	return flags;
}
static inline void irq_restore(u32 flags) {
	asm volatile("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

#endif
