#include "ata.h"
#include "common.h"

#define MAX_CHANNELS 4
#define MAX_DISKS    (MAX_CHANNELS * 2)

// Регистры канала (смещение от io)
#define R_DATA   0
#define R_ERROR  1
#define R_COUNT  2
#define R_LBA0   3
#define R_LBA1   4
#define R_LBA2   5
#define R_DRIVE  6
#define R_STATUS 7
#define R_CMD    7

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

#define CMD_READ      0x20
#define CMD_READ_EXT  0x24
#define CMD_WRITE     0x30
#define CMD_WRITE_EXT 0x34
#define CMD_IDENTIFY  0xEC
#define CMD_FLUSH     0xE7

#define CTRL_RESET 0x04

#define TIMEOUT 2000000   // опросов статуса, один занимает порядка микросекунды

struct ata_channel {
	u16 io;     // 0x1F0 у первого канала
	u16 ctrl;   // 0x3F6 у первого канала
};

struct ata_disk {
	ata_channel ch;
	u8  slave;
	u32 sectors;
};

static ata_channel channels[MAX_CHANNELS];
static u8 channel_count = 0;
static ata_disk disks[MAX_DISKS];
static u8 disk_count = 0;

// Чтение альтернативного статуса: пауза, которая ничего не меняет в контроллере
static void ata_pause(const ata_channel &ch, u32 reads) {
	while(reads--) inb(ch.ctrl);
}

// Ждёт снятия BSY. Статус или -1, если не дождались
static int wait_ready(const ata_channel &ch) {
	ata_pause(ch, 4);   // 400 нс: раньше статус ещё может быть старым
	for(u32 i = 0; i < TIMEOUT; i++) {
		u8 st = inb(ch.io + R_STATUS);
		if(!(st & ST_BSY)) return st;
	}
	return -1;
}

// Ждёт конца фазы команды: drq = ST_DRQ, если диск должен ждать данные, иначе 0
static int wait_phase(const ata_channel &ch, u8 drq) {
	int st = wait_ready(ch);
	if(st < 0) return DISK_ERROR;
	if(st & (ST_ERR | ST_DF)) {
		u8 err = inb(ch.io + R_ERROR);
		return err ? err : DISK_ERROR;
	}
	return (st & ST_DRQ) == drq ? 0 : DISK_ERROR;
}

static int select_disk(const ata_disk &d, u8 bits) {
	if(wait_ready(d.ch) < 0) return DISK_ERROR;
	outb(d.ch.io + R_DRIVE, bits | (d.slave << 4));
	return wait_ready(d.ch) < 0 ? DISK_ERROR : 0;
}

static void reset_channel(const ata_channel &ch) {
	outb(ch.ctrl, CTRL_RESET);
	ata_pause(ch, 50);      // не меньше 5 мкс
	outb(ch.ctrl, 0);
	ata_pause(ch, 20000);   // не меньше 2 мс
	wait_ready(ch);
}

static void set_lba(u16 io, u8 count, u32 lba) {
	outb(io + R_COUNT, count);
	outb(io + R_LBA0, lba);
	outb(io + R_LBA1, lba >> 8);
	outb(io + R_LBA2, lba >> 16);
}

// Один сектор: команда + 256 слов через порт данных
static int transfer(const ata_disk &d, u32 lba, void *buf, bool write) {
	u16 io = d.ch.io;
	bool ext = lba >= 0x0FFFFFFF;   // дальше 28-битного адреса нужен LBA48
	int err = select_disk(d, 0xE0 | (ext ? 0 : lba >> 24));
	if(err) return err;

	if(ext) set_lba(io, 0, lba >> 24);   // сначала старшие байты, потом младшие
	set_lba(io, 1, lba);
	if(write) outb(io + R_CMD, ext ? CMD_WRITE_EXT : CMD_WRITE);
	else      outb(io + R_CMD, ext ? CMD_READ_EXT : CMD_READ);

	err = wait_phase(d.ch, ST_DRQ);
	if(err) return err;

	u32 words = 256;
	if(write) asm volatile("rep outsw" : "+S"(buf), "+c"(words) : "d"(io) : "memory");
	else      asm volatile("rep insw"  : "+D"(buf), "+c"(words) : "d"(io) : "memory");
	return wait_phase(d.ch, 0);
}

static int ata_access(u8 disk, u32 lba, void *buf, bool write) {
	if(disk >= disk_count || lba >= disks[disk].sectors) return DISK_ERROR;
	const ata_disk &d = disks[disk];

	u32 flags = irq_off();
	int err = transfer(d, lba, buf, write);
	if(err) {   // сбросить канал и попробовать ещё раз
		reset_channel(d.ch);
		err = transfer(d, lba, buf, write);
	}
	irq_back(flags);
	return err;
}

static int ata_read(u8 disk, u32 lba, void *buf) {
	return ata_access(disk, lba, buf, false);
}

static int ata_write(u8 disk, u32 lba, const void *buf) {
	return ata_access(disk, lba, (void*)buf, true);
}

static u32 ata_sectors(u8 disk) {
	return disk < disk_count ? disks[disk].sectors : 0;
}

// Диск дописывает то, что держал у себя в памяти. На это ему дают до 30 секунд
static void ata_off(u8 disk) {
	const ata_disk &d = disks[disk];
	u32 flags = irq_off();
	if(!select_disk(d, 0xA0)) {
		outb(d.ch.io + R_CMD, CMD_FLUSH);
		for(u8 i = 0; i < 15 && wait_ready(d.ch) < 0; i++);
	}
	irq_back(flags);
}

/* ---------- поиск ---------- */

static void add_channel(u16 io, u16 ctrl) {
	for(u8 i = 0; i < channel_count; i++) if(channels[i].io == io) return;
	if(io && channel_count < MAX_CHANNELS) channels[channel_count++] = {io, ctrl};
}

// Канал IDE-контроллера: в native-режиме порты лежат в BAR, иначе они стандартные
static void add_pci_channel(const pci_dev &dev, u8 bar, bool native, u16 io, u16 ctrl) {
	if(native) {
		io   = pci_read(dev.bus, dev.slot, dev.func, bar) & 0xFFFC;
		ctrl = (pci_read(dev.bus, dev.slot, dev.func, bar + 4) & 0xFFFC) + 2;
	}
	add_channel(io, ctrl);
}

static void add_controller(const pci_dev &dev) {
	add_pci_channel(dev, 0x10, dev.prog_if & 1, 0x1F0, 0x3F6);
	add_pci_channel(dev, 0x18, dev.prog_if & 4, 0x170, 0x376);
}

static void find_channels(void) {
	channel_count = 0;
	pci_each(0x0101, add_controller);
	if(channel_count) return;
	// машина без PCI
	add_channel(0x1F0, 0x3F6);
	add_channel(0x170, 0x376);
}

static bool identify(ata_disk &d) {
	u16 io = d.ch.io;
	if(inb(io + R_STATUS) == 0xFF) return false;   // на канале никого
	if(select_disk(d, 0xA0)) return false;

	// На пустом месте записанное в регистры не прочитается обратно
	outb(io + R_COUNT, 0x55);
	outb(io + R_LBA0, 0xAA);
	if(inb(io + R_COUNT) != 0x55 || inb(io + R_LBA0) != 0xAA) return false;

	set_lba(io, 0, 0);
	outb(io + R_CMD, CMD_IDENTIFY);
	if(wait_phase(d.ch, ST_DRQ)) return false;     // нет диска или это CD-ROM

	u16 id[256];
	for(u16 &word : id) word = inw(io + R_DATA);
	d.sectors = ata_id_sectors(id);
	return d.sectors != 0;
}

static u8 ata_probe(void) {
	u32 flags = irq_off();
	find_channels();
	disk_count = 0;
	for(u8 c = 0; c < channel_count; c++)
		for(u8 slave = 0; slave < 2; slave++) {
			ata_disk d = {channels[c], slave, 0};
			if(identify(d)) disks[disk_count++] = d;
		}
	irq_back(flags);
	return disk_count;
}

const disk_driver ata_driver = {ata_probe, ata_read, ata_write, ata_sectors, ata_off, nullptr, false};
