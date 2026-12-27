#ifndef HAL_COMMON_H
#define HAL_COMMON_H

#include "../../lib/in-out.h"

// Общее для драйверов дисков

#define DISK_ERROR 0xFF   // таймаут, нет диска, сектор за концом

struct pci_dev {
	u16 bus;
	u8  slot, func, prog_if;
};

// Вызывает found для каждого PCI-устройства класса cls (класс << 8 | подкласс)
void pci_each(u16 cls, void (*found)(const pci_dev &dev));

// Размер диска в секторах из ответа IDENTIFY
u32 ata_id_sectors(const u16 *id);

// Таймер на 2-м канале PIT: не зависит ни от прерываний, ни от скорости процессора.
// Опрашивать чаще, чем раз в 50 мс, иначе он досчитает позже
struct hal_timer {
	u32 left;
	u16 last, stuck;
};
hal_timer timer_ms(u32 ms);
bool timer_done(hal_timer &t);
void pause_ms(u32 ms);

// Обмен сектором не должен прерываться переключением потока
static inline u32 irq_off(void) {
	u32 flags;
	asm volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
	return flags;
}

static inline void irq_back(u32 flags) {
	asm volatile("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

#endif
