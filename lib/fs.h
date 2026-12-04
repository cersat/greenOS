#ifndef FS_H
#define FS_H

#include "in-out.h"

// Каждая часть файла физически занимает один 512-байтный сектор:
//   [0..507]   - данные (PART_SIZE байт, ФС отдаёт наружу только их)
//   [508..511] - LBA следующей части цепочки (0 = конец)
#define PART_SIZE 508

// Потолок для статических буферов в ядре. Сама цепочка длиной не ограничена,
// это только размер "за раз читаемого" куска (MAX_PARTS * PART_SIZE байт).
#define MAX_PARTS 64

typedef struct {
	char path[128];
	u32 mark_s;      // LBA марки (сам файл), 0 = файла нет
	u32 first;       // LBA первой части цепочки, 0 = частей нет
	u32 part_count;  // сколько частей реально в цепочке
} file;

extern u8 inited;
extern u32 bitmap_sectors;       // сколько 512-байтных секторов реально занимает bitmap
extern u32 data_start;           // где реально начинаются данные (diskptr + bitmap_sectors)
extern u32 data_sectors_total;   // сколько секторов данных реально адресует bitmap (зависит от размера диска)

void init_fs(void);
void format(char *name);

u32  alloc_sector(void);
void free_sector(u32 lba);

u32  getMarkS(u32 num);
void setMarkS(u32 num, u32 mark);

file getFile(u32 mark);
void writeFile(file *f);

// Работают с PART_SIZE (508) байтами данных - указатель на следующую часть
// наружу не отдаётся и снаружи не задаётся, ФС ведёт цепочку сама.
void setFile(u32 mark, u32 part, u8 *content);
u8   readFilePart(u32 mark, u32 part, u8 *out_buf);
u8   readFileByte(u32 mark, u64 offset, u8 *out);

u32  createFile(const char *path);
void deleteFile(u32 mark);
u32  findFile(const char *path);
void listFiles_(void (*print)(const char*));
void listFiles(void (*print)(const char*), const char *filter);

u32 count_sectors(u32 mark);   // сколько частей в файле (part_count из марки)

#endif
