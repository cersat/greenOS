#include "thread.h"

// Кольцевой односвязный список потоков. current - тот, что сейчас исполняется.
// main_tcb представляет исходный поток ядра (kmain) - он никогда не завершается,
// поэтому в кольце всегда остаётся хотя бы один живой узел.
struct TCB {
    u32 esp;
    u8 *stack_base;
    IClosure *closure;
    u8 dead;
    TCB *next;
};

static TCB main_tcb = {0, 0, 0, 0, &main_tcb};
static TCB *current = &main_tcb;

// Убирает из кольца подряд идущих мёртвых потоков сразу после from и
// освобождает их стек/замыкание/TCB - это безопасно, т.к. мёртвый поток
// никогда больше не исполняется. Возвращает первый живой узел после from
// (либо сам from, если больше некого выбрать).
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

thread_id thread_spawn(IClosure *closure, u32 stack_size) {
    u8 *stack = new u8[stack_size];
    TCB *t = new TCB();
    t->stack_base = stack;
    t->closure = closure;
    t->dead = 0;

    // Поддельный начальный кадр для thread_switch (см. thread_switch.asm):
    // popfd, pop edi, pop esi, pop ebx, pop ebp, ret - в этом порядке читает
    // стек при первом переключении на поток. ebx донесёт указатель на TCB
    // до thread_trampoline, ret уйдёт на сам thread_trampoline.
    u32 *sp = (u32 *)(stack + stack_size);
    *(--sp) = (u32)thread_trampoline;
    *(--sp) = 0;          // ebp
    *(--sp) = (u32)t;      // ebx
    *(--sp) = 0;          // esi
    *(--sp) = 0;          // edi
    *(--sp) = 0x202;       // eflags
    t->esp = (u32)sp;

    t->next = current->next;
    current->next = t;
    return t;
}

void thread_yield(void) {
    TCB *prev = current;
    TCB *next = reap_and_find_next(prev);
    if (next == prev) return; // других потоков нет
    current = next;
    thread_switch(&prev->esp, next->esp);
}

void thread_exit(void) {
    TCB *self = current;
    delete self->closure;
    self->closure = 0;
    self->dead = 1;

    TCB *next = reap_and_find_next(self);
    // next != self гарантировано: main_tcb никогда не становится dead
    current = next;
    u32 dummy;
    thread_switch(&dummy, next->esp);

    for (;;) __asm__ __volatile__("cli; hlt");
}

// В отличие от reap_and_find_next (чистит только то, что сразу мешает
// очередному переключению), здесь попутно подчищается всё кольцо целиком -
// thread_count часто вызывают как раз в циклах ожидания завершения потоков,
// так что это естественное и дешёвое (всё равно O(n) обход) место для этого.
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

extern "C" void thread_entry_c(TCB *t) {
    t->closure->invoke();
    thread_exit();
}
