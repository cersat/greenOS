#ifndef PROCESS_H
#define PROCESS_H

// Процесс - именованная группа потоков. Номер процесса (pid) - индекс в processes.
// pid 0 - "kernel", он есть всегда и умереть не может. Процесс исчезает сам,
// когда заканчивается его последний поток (return, thread_exit или process_kill).
// Потоки, созданные в обход этого API (thread_create), числятся за ядром при первом
// же вызове my_process_number().

#include "in-out.h"
#include "thread.h"
#include "syscalls.h"   // irq_save / irq_restore

#define PROCESS_MAX          255
#define PROCESS_MAX_THREADS  32
#define PROCESS_NAME_LEN     64

struct process {
	char name[PROCESS_NAME_LEN];
	u8 number;
	u8 threads_amount;
	u8 threads[PROCESS_MAX_THREADS];   // номера потоков (см. thread_self_id)
	u8 alive;                          // слот занят
};

extern process processes[PROCESS_MAX];
extern u8 processes_count;             // сколько процессов живо (включая kernel)

// ---- Запрос информации ----
u8 my_process_number(void);                    // pid процесса текущего потока
int process_of_thread(u8 thread);              // pid владельца потока или -1
u8 process_alive(u8 pid);                      // 1, если такой процесс есть
int process_find(const char *name);            // pid первого живого процесса с таким именем или -1
const char *process_name(u8 pid);              // имя или nullptr
u8 process_thread_count(u8 pid);               // сколько в процессе живых потоков (0 для несуществующего)

// ---- Управление ----
// Убить процесс: 0 - готово, 1 - такого процесса нет, 2 - это kernel (нельзя).
// Если вызывающий поток сам принадлежит процессу, он убивается последним и функция не вернётся.
u8 process_kill(u8 pid);
// Завершить текущий процесс целиком (для kernel - только текущий поток). Не возвращается.
void process_exit(void) __attribute__((noreturn));

// Внутреннее: занять/освободить слот. Для шаблонов ниже.
int process_alloc(const char *name);
void process_release(u8 pid);

// ---- Создание ----
// Все варианты принимают любую функцию и её аргументы, как thread_create.
// Возвращают 0 при успехе, 1 если процесса нет или в нём уже PROCESS_MAX_THREADS потоков.
template<class F, class... Args>
int process_add_thread_sized(u8 pid, u32 stack_size, int priority, F f, Args... args) {
	u32 flags = irq_save();   // чтобы новый поток не завершился раньше, чем мы его запишем
	if(!process_alive(pid) || processes[pid].threads_amount >= PROCESS_MAX_THREADS) {
		irq_restore(flags);
		return 1;
	}
	thread_id t = thread_create_sized(stack_size, priority, f, args...);
	processes[pid].threads[processes[pid].threads_amount++] = thread_id_of(t);
	irq_restore(flags);
	return 0;
}

template<class F, class... Args>
int process_add_thread(u8 pid, F f, Args... args) {
	return process_add_thread_sized(pid, THREAD_DEFAULT_STACK, 1, f, args...);
}

// Создать процесс с одним потоком, выполняющим f(args...). Возвращает pid или -1,
// если свободных слотов нет.
template<class F, class... Args>
int process_create_sized(const char *name, u32 stack_size, int priority, F f, Args... args) {
	int pid = process_alloc(name);
	if(pid < 0) return -1;
	if(process_add_thread_sized((u8)pid, stack_size, priority, f, args...)) {
		process_release((u8)pid);
		return -1;
	}
	return pid;
}

template<class F, class... Args>
int process_create(const char *name, F f, Args... args) {
	return process_create_sized(name, THREAD_DEFAULT_STACK, 1, f, args...);
}

template<class F, class... Args>
int process_create_prio(const char *name, int priority, F f, Args... args) {
	return process_create_sized(name, THREAD_DEFAULT_STACK, priority, f, args...);
}

#endif
