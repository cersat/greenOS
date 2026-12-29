#ifndef HAL_DISK_H
#define HAL_DISK_H

#include "../in-out.h"

// Драйвер диска. Диски нумеруются с 0, сектор - 512 байт, 0 = успех.
struct disk_driver {
	u8  (*probe)(void);                              // найти диски, вернуть их количество
	int (*read)(u8 disk, u32 lba, void *buf);
	int (*write)(u8 disk, u32 lba, const void *buf);
	u32 (*sectors)(u8 disk);                         // размер диска, 0 = неизвестен
	void (*off)(u8 disk);                            // сейчас выключат питание: дописать кеш. nullptr = нечего
	void (*release)(void);                           // загрузочного диска тут нет: вернуть железо BIOS. nullptr = нечего
	bool one_way;                                    // probe отбирает железо у BIOS насовсем
};

// Выбирает драйвер, который видит диск с этим ядром. 0 = найден, 1 = такого нет
int disk_init(void);

// Диск, с которого загрузилась ОС. 0 = успех
int disk_read_lba(u32 lba, void *buf);
int disk_write_lba(u32 lba, const void *buf);
u32 disk_get_total_sectors(void);
// Подготовить диск к выключению питания. После этого пользоваться им нельзя
void disk_off(void);

#endif
