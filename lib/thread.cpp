#include "thread.h"

// Кольцевой односвязный список потоков.
// main_tcb — исходный поток ядра (kmain), никогда не завершается.
struct TCB {
    u32  esp;
    u8  *stack_base;
    IClosure *closure;
    u8   dead;
    int  priority;       // ≥ 1
    u32  remaining;      // оставшийся квант в тиках
    TCB *next;
};

static TCB main_tcb = {0, 0, 0, 0, 1, THREAD_BASE_QUANTUM, &main_tcb};
static TCB *current = &main_tcb;

// Удаляет подряд идущих мёртвых потоков сразу после from.
// Возвращает первый живой узел после from (или сам from).
static TCB *reap_and_find_next(TCB *from) {
    TCB *p = from->next;
    while (p != from && p->dead) {
        TCB *dead = p;
        p = dead->next;
        from->next = p;
        delete[] dead->stack_base;
        delete dead;
    }
    return p;
}

// Переключает на next и выдаёт ему полный квант.
static void switch_to(TCB *prev, TCB *next) {
    if (next == prev) return;
    next->remaining = (u32)next->priority * THREAD_BASE_QUANTUM;
    current = next;
    thread_switch(&prev->esp, next->esp);
}

thread_id thread_spawn(IClosure *closure, u32 stack_size, int priority) {
    if (priority < 1) priority = 1;

    u8 *stack = new u8[stack_size];
    TCB *t = new TCB;
    t->stack_base = stack;
    t->closure    = closure;
    t->dead       = 0;
    t->priority   = priority;
    t->remaining  = (u32)priority * THREAD_BASE_QUANTUM;

    // Поддельный начальный кадр (см. thread_switch.asm)
    u32 *sp = (u32 *)(stack + stack_size);
    *(--sp) = (u32)thread_trampoline;
    *(--sp) = 0;              // ebp
    *(--sp) = (u32)t;         // ebx → TCB*
    *(--sp) = 0;              // esi
    *(--sp) = 0;              // edi
    *(--sp) = 0x202;          // eflags
    t->esp = (u32)sp;

    t->next = current->next;
    current->next = t;
    return t;
}

void thread_yield(void) {
    u32 flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    TCB *prev = current;
    TCB *next = reap_and_find_next(prev);
    switch_to(prev, next);
    __asm__ __volatile__("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

void thread_exit(void) {
    TCB *self = current;
    delete self->closure;
    self->closure = 0;
    self->dead = 1;

    TCB *next = reap_and_find_next(self);
    // next != self гарантировано (main_tcb бессмертный)
    current = next;
    next->remaining = (u32)next->priority * THREAD_BASE_QUANTUM;

    u32 dummy;
    thread_switch(&dummy, next->esp);

    for (;;) __asm__ __volatile__("cli; hlt");
}

u32 thread_count(void) {
    u32 n = 1;
    TCB *prev = current;
    TCB *p = current->next;
    while (p != current) {
        if (p->dead) {
            TCB *dead = p;
            p = dead->next;
            prev->next = p;
            delete[] dead->stack_base;
            delete dead;
        } else {
            n++;
            prev = p;
            p = p->next;
        }
    }
    return n;
}

void thread_set_priority(thread_id id, int priority) {
    if (!id || priority < 1) return;
    id->priority = priority;
    // Если это текущий поток — сразу пересчитаем оставшийся квант
    if (id == current) {
        id->remaining = (u32)priority * THREAD_BASE_QUANTUM;
    }
}

int thread_get_priority(thread_id id) {
    return id ? id->priority : 0;
}

// Задать приоритеты из массива.
// Обходит кольцо начиная с current->next (т.е. пропускает main_tcb,
// если он сейчас текущий, и идёт по "рабочим" потокам).
void thread_set_priorities(const int *prios, u32 count) {
    if (!prios || count == 0) return;

    TCB *p = current->next;
    u32 i = 0;
    while (p != current && i < count) {
        if (!p->dead) {
            int pr = prios[i];
            if (pr < 1) pr = 1;
            p->priority = pr;
            // remaining обновляем только если это не текущий поток
            // (у текущего лучше не сбрасывать резко)
            if (p != current) {
                p->remaining = (u32)pr * THREAD_BASE_QUANTUM;
            }
            i++;
        }
        p = p->next;
    }
}

// Вызывать из IRQ0 (после EOI).
// Здесь происходит настоящее вытеснение.
void thread_tick(void) {
    if (current->remaining > 0)
        --current->remaining;

    if (current->remaining == 0) {
        TCB *prev = current;
        TCB *next = reap_and_find_next(prev);
        switch_to(prev, next);
    }
}

extern "C" void thread_entry_c(TCB *t) {
    t->closure->invoke();
    thread_exit();
}