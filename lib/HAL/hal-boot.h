#ifndef HAL_BOOT_H
#define HAL_BOOT_H

#include "../in-out.h"

// Чем загрузились. Для UEFI эту структуру заполняет bootx64.asm, а boot.asm обнуляет magic.
// Оба прыгают в 0x10000 в 32 битах без страниц и прерываний, свой стек,
// сегменты: код 0x08, данные 0x10
#define BOOT_UEFI 0x49464555   // "UEFI"

struct boot_info {
	u32 magic;
	u32 screen, screen_high;   // адрес кадра из GOP, младшая и старшая половины
	u32 pitch;                 // байт в строке: PixelsPerScanLine * 4
	u32 width, height;
	u32 rgb;                   // 1 = PixelRedGreenBlue, 0 = PixelBlueGreenRed
	u32 acpi;                  // где RSDP, начало таблиц ACPI. 0 = нет
};

#define BOOT ((const volatile boot_info*)0x7000)

static inline bool boot_uefi(void) {
	return BOOT->magic == BOOT_UEFI;
}

// Приводит железо к тому виду, в котором его оставляет BIOS
void boot_init(void);

// Адрес, по которому виден кусок памяти выше 4 ГБ (для адресов ниже - он сам). 0 = не достать
u32 reach(u32 low, u32 high, u32 size);

#endif
