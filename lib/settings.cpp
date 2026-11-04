#include "settings.h"
#include "fs.h"

#define SETTINGS_PARTS 8
#define SETTINGS_SIZE  (SETTINGS_PARTS * PART_SIZE)

u8 settings[SETTINGS_SIZE];

s16 settings_read(u16 set) {
	if(set >= SETTINGS_SIZE) return -1;
	u32 sector = findFile("/settings.bin");
	if(sector) {
		for(u32 i = 0; i < SETTINGS_PARTS; i++) readFilePart(sector, i, &settings[i * PART_SIZE]);
		return (s16)settings[set];
	}
	return -1;
}

s8 settings_write(u16 set, u8 write) {
	if(set >= SETTINGS_SIZE) return -1;
	u32 sector = findFile("/settings.bin");
	if(sector) {
		for(u32 i = 0; i < SETTINGS_PARTS; i++) readFilePart(sector, i, &settings[i * PART_SIZE]);
		settings[set] = write;
		for(u32 i = 0; i < SETTINGS_PARTS; i++) setFile(sector, i, &settings[i * PART_SIZE]);
		return 0;
	}
	return -1;
}

void settings_create() {
	createFile("/settings.bin");
}
