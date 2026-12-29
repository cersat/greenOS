#include "hal-boot.h"

#define APIC_BASE 0x1B   // регистр процессора

static void wrmsr(u32 reg, u32 low, u32 high) {
	asm volatile("wrmsr" : : "c"(reg), "a"(low), "d"(high));
}

// UEFI работает с APIC напрямую, а нам нужны прерывания от старого PIC
static void apic_init(void) {
	u32 low, high;
	asm volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(APIC_BASE));
	low &= ~0xC00;
	wrmsr(APIC_BASE, low, high);            // выключение сбрасывает и таймер прошивки
	wrmsr(APIC_BASE, low | 0x800, high);
	u32 apic = low & 0xFFFFF000;
	mmio_write32(apic + 0xF0, 0x1FF);       // разрешить
	mmio_write32(apic + 0x350, 0x700);      // вход LINT0 - это PIC
}

#define PAGE (4u << 20)
#define WINDOW 0x10000000   // обычная память, ядро так далеко не заходит

u32 reach(u32 low, u32 high, u32 size) {
	static u32 pages[1024] __attribute__((aligned(4096)));
	static u32 next = WINDOW / PAGE;
	if(!high) return low;
	if(high >> 8 || size > 16 * PAGE) return 0;   // страницы по 4 МБ видят только 40 бит адреса

	// Все адреса остаются как были, кроме окна. Старшие биты адреса лежат в битах 13-20
	if(!pages[0]) for(u32 i = 0; i < 1024; i++) pages[i] = i * PAGE | 0x83;
	u32 offset = low % PAGE, window = next * PAGE + offset;
	for(u64 at = (u64)high << 32 | (low - offset), end = at + offset + size; at < end; at += PAGE)
		pages[next++] = (u32)at | (u32)(at >> 32) << 13 | 0x93;   // 0x10 = без кеша
	asm volatile(
		"movl %%cr4, %%eax; orl $0x10, %%eax; movl %%eax, %%cr4\n"
		"movl %0, %%cr3\n"
		"movl %%cr0, %%eax; orl $0x80000000, %%eax; movl %%eax, %%cr0"
		: : "r"(pages) : "eax", "memory");
	return window;
}

void boot_init(void) {
	if(boot_uefi()) apic_init();
}
