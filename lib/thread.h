#ifndef THREAD_H
#define THREAD_H

// Кооперативная многопоточность. Переключение происходит только внутри
// thread_yield() - вызывающий сам решает, когда отдать процессор, то есть
// это не вытесняющая многозадачность (таймер/IRQ0 в ядре не включены,
// см. idt_init() в kernel.cpp - все IRQ замаскированы).
//
// thread_create(f, args...) запускает f(args...) в новом потоке со своим
// стеком; f может быть любой функцией (или функтором без состояния) с
// любым числом аргументов любых типов - они копируются внутрь потока,
// как в std::thread. Возврат из f равносилен вызову thread_exit().
//
// Переключение контекста - lib/../thread_switch.asm (thread_switch,
// thread_trampoline), реализация scheduler'а - lib/thread.cpp.

#include "in-out.h"

struct TCB;              // определён в thread.cpp
typedef TCB *thread_id;

// Стек потока по умолчанию. Куча ядра всего CXX_HEAP_SIZE байт (см. cxx.h),
// так что стеки должны быть маленькими - при глубокой рекурсии/больших
// локальных буферах в потоке используйте thread_create_sized.
#define THREAD_DEFAULT_STACK 4096u

extern "C" {
void thread_switch(u32 *save_esp_to, u32 new_esp); // thread_switch.asm
void thread_trampoline(void);                       // thread_switch.asm
}

// ---------- type-erased замыкание: функция + аргументы по значению ----------

struct IClosure {
    virtual void invoke() = 0;
    virtual ~IClosure() {}
};

// Своя мини-замена std::tuple (в ядре нет <tuple>/<utility>) - хранит
// аргументы по значению через рекурсивное наследование.
template<class... T> struct TArgs {};
template<class H, class... T> struct TArgs<H, T...> : TArgs<T...> {
    H head;
    TArgs(H h, T... t) : TArgs<T...>(t...), head(h) {}
};

// Распаковывает TArgs обратно в вызов f(a0, a1, ..., aN) - рекурсивно
// переносит по одному аргументу из начала хвоста в конец уже собранных (acc),
// пока хвост не опустеет.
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

// Нешаблонная часть - реально создаёт TCB и стек, встраивает поток в очередь.
thread_id thread_spawn(IClosure *closure, u32 stack_size);

template<class F, class... Args>
thread_id thread_create_sized(u32 stack_size, F f, Args... args) {
    IClosure *c = new Closure<F, Args...>(f, args...);
    return thread_spawn(c, stack_size);
}

template<class F, class... Args>
thread_id thread_create(F f, Args... args) {
    return thread_create_sized<F, Args...>(THREAD_DEFAULT_STACK, f, args...);
}

// Отдать процессор следующему готовому потоку; вернётся сюда, когда очередь
// дойдёт обратно. Единственная точка переключения - зовите её в циклах
// ожидания/длинной работе, если хотите дать другим потокам выполниться.
void thread_yield(void);

// Завершить текущий поток. Вызывается автоматически после возврата функции
// потока - явно нужен только для досрочного выхода.
void thread_exit(void) __attribute__((noreturn));

// Сколько потоков сейчас живо (включая текущий, вызвавший эту функцию).
u32 thread_count(void);

#endif
