#include "acpi.h"
#include "../hal-boot.h"
#include "../hal-timer.h"
#include "../../string.h"

// Поля таблицы FADT
#define F_DSDT       40
#define F_SMI_CMD    48
#define F_ENABLE     52
#define F_PM1A_EVT   56
#define F_PM1A_CNT   64
#define F_GPE0       80
#define F_PM1_LEN    88   // длина PM1_EVT
#define F_GPE0_LEN   92
#define F_FLAGS      112
#define F_RESET      116
#define F_RESET_VAL  128
#define F_X_DSDT     140
#define FLAG_RESET   (1 << 10)

#define CNT_ACPI_ON  (1 << 0)
#define CNT_TYPE     (7 << 10)
#define CNT_SLEEP    (1 << 13)

static const u8 *fadt;
static u8 sleep_type[2];   // что писать в PM1a и PM1b, чтобы выключиться
static bool can_sleep;

static u32 get32(const u8 *p) {
	u32 value;
	memcpy(&value, p, 4);
	return value;
}

static const u8 *map(u32 low, u32 high) {
	return (const u8*)reach(low, high, 0x100000);
}

static const u8 *scan_rsdp(u32 from, u32 to) {
	for(; from < to; from += 16) {
		const u8 *p = (const u8*)from;
		if(memcmp(p, "RSD PTR ", 8)) continue;
		u8 sum = 0;
		for(u8 i = 0; i < 20; i++) sum += p[i];
		if(!sum) return p;
	}
	return nullptr;
}

static const u8 *find_rsdp(void) {
	if(boot_uefi()) return (const u8*)BOOT->acpi;
	u32 ebda = *(volatile u16*)0x40E << 4;
	const u8 *found = ebda ? scan_rsdp(ebda, ebda + 1024) : nullptr;
	return found ? found : scan_rsdp(0xE0000, 0x100000);
}

static u8 package_number(const u8 *&p) {
	if(*p == 0x0A) p++;   // дальше байт, а 0 и 1 пишутся без этого
	return *p++;
}

// Код выключения лежит в программе для ACPI: Name(_S5_, Package{a, b, ...}).
// Саму программу не выполняем, ищем в ней только эту запись
static void find_s5(const u8 *table) {
	u32 size = get32(table + 4);
	for(u32 i = 36; !can_sleep && i + 12 < size; i++) {
		const u8 *p = table + i;
		if(memcmp(p, "_S5_\x12", 5)) continue;
		p += 5;
		p += (*p >> 6) + 2;   // длина пакета и число элементов
		sleep_type[0] = package_number(p);
		sleep_type[1] = package_number(p);
		can_sleep = true;
	}
}

static bool acpi_find(void) {
	if(fadt) return true;
	const u8 *rsdp = find_rsdp();
	if(!rsdp) return false;
	bool wide = !get32(rsdp + 16);   // таблицы только в новом списке, с адресами по 8 байт
	const u8 *list = wide ? map(get32(rsdp + 24), get32(rsdp + 28)) : (const u8*)get32(rsdp + 16);
	if(!list) return false;

	u32 size = get32(list + 4);
	for(u32 i = 36; i < size; i += wide ? 8 : 4) {
		const u8 *table = map(get32(list + i), wide ? get32(list + i + 4) : 0);
		if(!table) continue;
		if(!memcmp(table, "SSDT", 4)) find_s5(table);
		if(memcmp(table, "FACP", 4)) continue;
		fadt = table;
		const u8 *dsdt = (const u8*)get32(fadt + F_DSDT);
		if(!dsdt && get32(fadt + 4) >= F_X_DSDT + 8) dsdt = map(get32(fadt + F_X_DSDT), get32(fadt + F_X_DSDT + 4));
		if(dsdt) find_s5(dsdt);
	}
	return fadt;
}

static void acpi_reboot(void) {
	if(!acpi_find() || get32(fadt + 4) <= F_RESET_VAL || !(get32(fadt + F_FLAGS) & FLAG_RESET)) return;
	u32 low = get32(fadt + F_RESET + 4), high = get32(fadt + F_RESET + 8);
	if(fadt[F_RESET] == 1) outb(low, fadt[F_RESET_VAL]);
	else if(!fadt[F_RESET] && (low = reach(low, high, 1))) *(volatile u8*)low = fadt[F_RESET_VAL];
	pause_ms(100);
}

// Блок регистров событий: первая половина - что случилось, вторая - что разрешено.
// Незакрытое событие сразу разбудило бы компьютер
static void quiet(u16 block, u8 size, bool forbid) {
	for(u8 i = 0; block && i < size / 2; i++) {
		if(forbid) outb(block + size / 2 + i, 0);
		outb(block + i, 0xFF);
	}
}

static void acpi_off(void) {
	if(!acpi_find() || !can_sleep) return;
	u16 control[2] = {(u16)get32(fadt + F_PM1A_CNT), (u16)get32(fadt + F_PM1A_CNT + 4)};
	if(!control[0]) return;

	u16 smi = get32(fadt + F_SMI_CMD);
	if(!(inw(control[0]) & CNT_ACPI_ON) && smi && fadt[F_ENABLE]) {
		outb(smi, fadt[F_ENABLE]);   // питанием пока командует BIOS, забираем
		hal_timer t = timer_ms(3000);
		while(!(inw(control[0]) & CNT_ACPI_ON) && !timer_done(t));
	}

	cli();
	for(u8 i = 0; i < 2; i++) {
		quiet(get32(fadt + F_GPE0 + i * 4), fadt[F_GPE0_LEN + i], true);
		quiet(get32(fadt + F_PM1A_EVT + i * 4), fadt[F_PM1_LEN], false);
	}
	u16 value[2];
	for(u8 i = 0; i < 2; i++) if(control[i]) {
		value[i] = (inw(control[i]) & ~(CNT_TYPE | CNT_SLEEP)) | (sleep_type[i] & 7) << 10;
		outw(control[i], value[i]);
	}
	for(u8 i = 0; i < 2; i++) if(control[i]) outw(control[i], value[i] | CNT_SLEEP);
	pause_ms(5000);
}

const power_driver acpi_driver = {acpi_reboot, acpi_off};
