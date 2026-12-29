#include "cxx.h"
#include "in-out.h"
#include "video.h"
#include "syscalls.h"

typedef decltype(sizeof(0)) size_t;

/* ---------- запуск глобальных конструкторов ---------- */

// Границы секций задаёт linker.ld
extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);
extern void (*__ctors_start[])(void);
extern void (*__ctors_end[])(void);

void cxx_init(void) {
	// .init_array - по порядку, от начала к концу
	for (void (**f)(void) = __init_array_start; f < __init_array_end; f++)
		(*f)();

	// .ctors (старый формат GCC) - в обратном порядке, от конца к началу
	for (void (**f)(void) = __ctors_end; f > __ctors_start; )
		(*--f)();
}

/* ---------- куча ---------- */

// Блоки лежат в куче подряд, перед каждым - заголовок. Свободные соседние
// блоки склеиваются при delete. Выдача - первый подходящий (first fit).
struct Block {
	u32 size;    // размер данных в байтах (кратен 16)
	u32 used;    // 1 - занят, 0 - свободен
	u32 pad[2];  // добивка заголовка до 16 байт, чтобы данные были выровнены
};

static u8 heap[CXX_HEAP_SIZE] __attribute__((aligned(16)));
static u32 heap_top = 0;   // сколько байт кучи уже разбито на блоки

static void oom(void) {
	write_string("\nout of memory\n");
	for (;;) __asm__ __volatile__("cli; hlt");
}

static void *heap_alloc(u32 n) {
	u32 irq = irq_save();
	if (n == 0) n = 1;
	n = (n + 15) & ~15u;

	u32 off = 0;
	while (off < heap_top) {
		Block *b = (Block*)&heap[off];
		if (!b->used && b->size >= n) {
			// отрезаем хвост, если он вмещает ещё один блок
			if (b->size >= n + sizeof(Block) + 16) {
				Block *rest = (Block*)&heap[off + sizeof(Block) + n];
				rest->size = b->size - n - sizeof(Block);
				rest->used = 0;
				b->size = n;
			}
			b->used = 1;
			irq_restore(irq);
			return (void*)(b + 1);
		}
		off += sizeof(Block) + b->size;
	}

	if (heap_top + sizeof(Block) + n > CXX_HEAP_SIZE) oom();
	Block *b = (Block*)&heap[heap_top];
	b->size = n;
	b->used = 1;
	heap_top += sizeof(Block) + n;
	irq_restore(irq);
	return (void*)(b + 1);
}

static void heap_free(void *p) {
	if (!p) return;
	u32 irq = irq_save();
	((Block*)p - 1)->used = 0;

	// склеиваем подряд идущие свободные блоки
	u32 off = 0;
	while (off < heap_top) {
		Block *b = (Block*)&heap[off];
		u32 next = off + sizeof(Block) + b->size;
		if (!b->used && next < heap_top) {
			Block *nb = (Block*)&heap[next];
			if (!nb->used) {
				b->size += sizeof(Block) + nb->size;
				continue;   // тот же блок ещё раз - вдруг следом тоже свободный
			}
		}
		off = next;
	}
	irq_restore(irq);
}

void *operator new(size_t n)   { return heap_alloc((u32)n); }
void *operator new[](size_t n) { return heap_alloc((u32)n); }
void operator delete(void *p) noexcept   { heap_free(p); }
void operator delete[](void *p) noexcept { heap_free(p); }
void operator delete(void *p, size_t) noexcept   { heap_free(p); }
void operator delete[](void *p, size_t) noexcept { heap_free(p); }

/* ---------- то, чего требует компилятор ---------- */

extern "C" {

// вызов чисто виртуальной функции - это всегда ошибка в коде
void __cxa_pure_virtual(void) {
	write_string("\npure virtual call\n");
	for (;;) __asm__ __volatile__("cli; hlt");
}

// деструкторы глобальных объектов: ядро никогда не завершается, поэтому
// регистрировать их незачем
int __cxa_atexit(void (*)(void *), void *, void *) { return 0; }


// дескриптор модуля для __cxa_atexit (переменная, манглинг ей не грозит)
void *__dso_handle = 0;

/* ---------- 64 битное умножение и деление ---------- */

u64 __udivmoddi4(u64 num, u64 den, u64* rem_p) {
    u64 quot = 0;
    u64 qbit = 1;

    if (den == 0) {
        return 0; // Or trigger your kernel panic / divide-by-zero handler
    }

    // Left-align divisor with numerator
    while ((s64)den >= 0) {
        den <<= 1;
        qbit <<= 1;
    }

    while (qbit) {
        if (den <= num) {
            num -= den;
            quot += qbit;
        }
        den >>= 1;
        qbit >>= 1;
    }

    if (rem_p) {
        *rem_p = num;
    }

    return quot;
}

u64 __udivdi3(u64 num, u64 den) {
    return __udivmoddi4(num, den, nullptr);
}

u64 __umoddi3(u64 num, u64 den) {
    u64 rem = 0;
    __udivmoddi4(num, den, &rem);
    return rem;
}

}