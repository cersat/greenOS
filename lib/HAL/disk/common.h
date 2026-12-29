#ifndef DISK_COMMON_H
#define DISK_COMMON_H

#include "../../in-out.h"
#include "../pci/pci.h"
#include "../hal-timer.h"

// Общее для драйверов дисков

#define DISK_ERROR 0xFF   // таймаут, нет диска, сектор за концом

// Размер диска в секторах из ответа IDENTIFY
u32 ata_id_sectors(const u16 *id);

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
