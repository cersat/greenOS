#ifndef THREAD_H
#define THREAD_H

// Вытесняющая многопоточность.
// Переключение происходит:
//   1) принудительно из обработчика таймера (thread_tick)
//   2) добровольно через thread_yield()
//
// Каждый поток имеет priority ≥ 1.
// Квант времени = priority * THREAD_BASE_QUANTUM тиков таймера.
// Чем выше priority — тем больше процессорного времени получает поток.
//
// Приоритеты можно задавать:
//   - при создании потока
//   - позже через thread_set_priority
//   - сразу массивом через thread_set_priorities

#include "in-out.h"
#include "video.h"

struct TCB;
typedef TCB *thread_id;

#define THREAD_DEFAULT_STACK   8192u
#define THREAD_BASE_QUANTUM    5u     // базовый квант в тиках таймера

extern "C" {
void thread_switch(u32 *save_esp_to, u32 new_esp);
void thread_trampoline(void);
}

// ---------- type-erased замыкание ----------

struct IClosure {
    virtual void invoke() = 0;
    virtual ~IClosure() {}
};

template<class... T> struct TArgs {};
template<class H, class... T> struct TArgs<H, T...> : TArgs<T...> {
    H head;
    TArgs(H h, T... t) : TArgs<T...>(t...), head(h) {}
};

template<class F, class... Acc>
void call_unpack(F &f, TArgs<> &, Acc... acc) { f(acc...); }

template<class F, class H, class... T, class... Acc>
void call_unpack(F &f, TArgs<H, T...> &t, Acc... acc) {
    call_unpack(f, static_cast<TArgs<T...>&>(t), acc..., t.head);
}

template<class F, class... Args>
struct Closure : IClosure {
    F f;
    TArgs<Args...> args;
    Closure(F f_, Args... a) : f(f_), args(a...) {}
    void invoke() override { call_unpack(f, args); }
};

// ---------- API ----------

thread_id thread_spawn(IClosure *closure, u32 stack_size, int priority = 1);

// Создание с явным размером стека и приоритетом
template<class F, class... Args>
thread_id thread_create_sized(u32 stack_size, int priority, F f, Args... args) {
    if (priority < 1) priority = 1;
    IClosure *c = new Closure<F, Args...>(f, args...);
    return thread_spawn(c, stack_size, priority);
}

// Создание с приоритетом по умолчанию (= 1)
template<class F, class... Args>
thread_id thread_create(F f, Args... args) {
    return thread_create_sized(THREAD_DEFAULT_STACK, 1, f, args...);
}

// Удобный вариант только с приоритетом
template<class F, class... Args>
thread_id thread_create_prio(int priority, F f, Args... args) {
    return thread_create_sized(THREAD_DEFAULT_STACK, priority, f, args...);
}

// Добровольная отдача процессора
void thread_yield(void);

// Завершение текущего потока
void thread_exit(void) __attribute__((noreturn));

// Сколько живых потоков (включая текущий)
u32 thread_count(void);

// Управление приоритетами
void thread_set_priority(thread_id id, int priority);
int  thread_get_priority(thread_id id);

// Задать приоритеты сразу из массива.
// prios[0] применяется к самому старому потоку после main,
// prios[1] — к следующему и т.д.
// count — сколько значений взять из массива.
// Если потоков меньше, чем count — лишние значения игнорируются.
void thread_set_priorities(const int *prios, u32 count);

// === ВАЖНО ===
// Вызывать из обработчика таймера (IRQ0) после отправки EOI.
// Именно здесь происходит вытеснение, когда квант закончился.
void thread_tick(void);

#endif