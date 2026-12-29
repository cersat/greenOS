#include "common.h"

u32 ata_id_sectors(const u16 *id) {
	if(!(id[83] & (1 << 10))) return id[60] | ((u32)id[61] << 16);   // нет LBA48
	if(id[102] || id[103]) return U32_MAX;                            // больше 2 ТБ в u32 не влезает
	return id[100] | ((u32)id[101] << 16);
}
