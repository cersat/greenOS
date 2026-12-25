#include "process.h"

// Массив нулевой (лежит в .bss и не раздувает ядро на диске); запись kernel
// заполняется конструктором, который запускает cxx_init() до kmain().
process processes[PROCESS_MAX];
u8 processes_count;

__attribute__((constructor)) static void init_kernel_process(void) {
	const char name[] = "kernel";
	for(u8 i = 0; i < sizeof(name); i++) processes[0].name[i] = name[i];
	processes[0].number = 0;
	processes[0].threads_amount = 1;   // основной поток ядра (номер 0)
	processes[0].threads[0] = 0;
	processes[0].alive = 1;
	processes_count = 1;
}

static u8 hook_set = 0;

// Поток закончился - убираем его из процесса; пустой процесс (кроме kernel) исчезает.
static void on_thread_exit(u8 thread) {
	u32 flags = irq_save();
	for(int p = 0; p < PROCESS_MAX; p++) {
		if(!processes[p].alive) continue;
		process &pr = processes[p];
		for(u8 j = 0; j < pr.threads_amount; j++) {
			if(pr.threads[j] != thread) continue;
			pr.threads[j] = pr.threads[--pr.threads_amount];
			if(p != 0 && pr.threads_amount == 0) {
				pr.alive = 0;
				processes_count--;
			}
			irq_restore(flags);
			return;
		}
	}
	irq_restore(flags);
}

static void ensure_hook(void) {
	if(hook_set) return;
	thread_set_exit_hook(on_thread_exit);
	hook_set = 1;
}

u8 process_alive(u8 pid) {
	return pid < PROCESS_MAX && processes[pid].alive;
}

int process_of_thread(u8 thread) {
	u32 flags = irq_save();
	for(int p = 0; p < PROCESS_MAX; p++) {
		if(!processes[p].alive) continue;
		for(u8 j = 0; j < processes[p].threads_amount; j++) {
			if(processes[p].threads[j] == thread) {
				irq_restore(flags);
				return p;
			}
		}
	}
	irq_restore(flags);
	return -1;
}

u8 my_process_number(void) {
	ensure_hook();
	u8 thread = thread_self_id();
	int p = process_of_thread(thread);
	if(p >= 0) return (u8)p;
	// нет привязанного процесса - числим за системой
	u32 flags = irq_save();
	if(processes[0].threads_amount < PROCESS_MAX_THREADS)
		processes[0].threads[processes[0].threads_amount++] = thread;
	irq_restore(flags);
	return 0;
}

static u8 same_name(const char *a, const char *b) {
	while(*a && *a == *b) { a++; b++; }
	return *a == *b;
}

int process_find(const char *name) {
	for(int p = 0; p < PROCESS_MAX; p++)
		if(processes[p].alive && same_name(processes[p].name, name)) return p;
	return -1;
}

const char *process_name(u8 pid) {
	return process_alive(pid) ? processes[pid].name : nullptr;
}

u8 process_thread_count(u8 pid) {
	return process_alive(pid) ? processes[pid].threads_amount : 0;
}

int process_alloc(const char *name) {
	ensure_hook();
	u32 flags = irq_save();
	for(int p = 1; p < PROCESS_MAX; p++) {
		if(processes[p].alive) continue;
		process &pr = processes[p];
		u8 i = 0;
		for(; name && name[i] && i < PROCESS_NAME_LEN - 1; i++) pr.name[i] = name[i];
		pr.name[i] = 0;
		pr.number = (u8)p;
		pr.threads_amount = 0;
		pr.alive = 1;
		processes_count++;
		irq_restore(flags);
		return p;
	}
	irq_restore(flags);
	return -1;
}

void process_release(u8 pid) {
	u32 flags = irq_save();
	if(pid != 0 && pid < PROCESS_MAX && processes[pid].alive) {
		processes[pid].alive = 0;
		processes[pid].threads_amount = 0;
		processes_count--;
	}
	irq_restore(flags);
}

u8 process_kill(u8 pid) {
	if(pid == 0) return 2;
	u32 flags = irq_save();
	if(!process_alive(pid)) {
		irq_restore(flags);
		return 1;
	}
	// Список потоков копируем: thread_kill_id через хук сам правит processes[pid].threads
	u8 ids[PROCESS_MAX_THREADS];
	u8 n = processes[pid].threads_amount;
	for(u8 i = 0; i < n; i++) ids[i] = processes[pid].threads[i];
	irq_restore(flags);

	u8 me = thread_self_id();
	u8 kill_self = 0;
	for(u8 i = 0; i < n; i++) {
		if(ids[i] == me) kill_self = 1;
		else thread_kill_id(ids[i]);
	}
	if(kill_self) thread_exit();   // себя - последним, не возвращается
	return 0;
}

void process_exit(void) {
	u8 pid = my_process_number();
	if(pid != 0) process_kill(pid);
	thread_exit();
}
