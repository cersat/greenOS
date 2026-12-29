#include "ahci.h"
#include "common.h"
#include "../../string.h"

#define MAX_DISKS 8

// Регистры контроллера (смещение от BAR5)
#define H_CTL   0x04
#define H_PORTS 0x0C   // маска существующих портов
#define H_CAP2  0x24
#define H_BOHC  0x28

#define CTL_AHCI_EN (1u << 31)
#define CAP2_BOH    (1 << 0)   // есть передача контроллера от BIOS к ОС
#define BOHC_BIOS   (1 << 0)
#define BOHC_OS     (1 << 1)

// Регистры порта (смещение от 0x100 + порт * 0x80)
#define P_LIST    0x00
#define P_LIST_HI 0x04
#define P_FIS     0x08
#define P_FIS_HI  0x0C
#define P_IRQ     0x10
#define P_IRQ_EN  0x14
#define P_CMD     0x18
#define P_TASK    0x20
#define P_SIG     0x24
#define P_LINK    0x28
#define P_LINKCTL 0x2C
#define P_LINKERR 0x30
#define P_ISSUE   0x38

#define CMD_START   (1 << 0)
#define CMD_FIS     (1 << 4)
#define CMD_FIS_ON  (1 << 14)
#define CMD_LIST_ON (1 << 15)

#define IRQ_ERRORS 0x78000000   // ошибки диска, шины и линии
#define SIG_ATAPI  0xEB140101

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

#define ATA_READ_DMA      0xC8
#define ATA_READ_DMA_EXT  0x25
#define ATA_WRITE_DMA     0xCA
#define ATA_WRITE_DMA_EXT 0x35
#define ATA_IDENTIFY      0xEC
#define ATA_FLUSH         0xE7

#define US_ENGINE  1000000   // остановка порта: по спецификации до 500 мс
#define US_COMMAND 5000000

struct command_header {
	u16 flags;
	u16 prd_count;
	u32 bytes;
	u32 table, table_hi;
	u32 reserved[4];
};

struct command_table {
	u8  fis[64];
	u8  atapi[16];
	u8  reserved[48];
	u32 data, data_hi;
	u32 reserved2;
	u32 data_size;   // байт минус 1
};

struct ahci_disk {
	u32 port;        // адрес регистров порта
	u32 sectors;
};

// Регистры порта, которые настроил BIOS: возвращаем их, если диск не наш,
// иначе INT13h перестанет с ним работать
struct port_state {
	u32 list, list_hi, fis, fis_hi, irq_en, cmd;
};

// С этой памятью работает сам контроллер. Набор один: занят всегда только один порт
static command_header list[32]      __attribute__((aligned(1024)));
static u8 fis_area[256]             __attribute__((aligned(256)));
static command_table table          __attribute__((aligned(128)));
static u8 dma_buf[512]              __attribute__((aligned(512)));

static ahci_disk disks[MAX_DISKS];
static u8 disk_count = 0;
static u32 active_port = 0;   // порт, которому отданы буферы, 0 = никакому
static port_state saved;

static void pause_us(u32 us) {
	while(us--) inb(0x80);   // чтение этого порта занимает около микросекунды
}

// Ждёт, пока в регистре погаснут биты mask. false = не дождались
static bool wait_clear(u32 reg, u32 mask, u32 us) {
	for(; mmio_read32(reg) & mask; us--) {
		if(!us) return false;
		pause_us(1);
	}
	return true;
}

static void set_bits(u32 reg, u32 bits) {
	mmio_write32(reg, mmio_read32(reg) | bits);
}

static void clear_bits(u32 reg, u32 bits) {
	mmio_write32(reg, mmio_read32(reg) & ~bits);
}

// Биты этих регистров гасятся записью единицы
static void clear_errors(u32 port) {
	mmio_write32(port + P_LINKERR, mmio_read32(port + P_LINKERR));
	mmio_write32(port + P_IRQ, mmio_read32(port + P_IRQ));
}

static bool port_stop(u32 port) {
	clear_bits(port + P_CMD, CMD_START);
	if(!wait_clear(port + P_CMD, CMD_LIST_ON, US_ENGINE)) return false;
	clear_bits(port + P_CMD, CMD_FIS);
	return wait_clear(port + P_CMD, CMD_FIS_ON, US_ENGINE);
}

static bool port_start(u32 port) {
	set_bits(port + P_CMD, CMD_FIS);
	if(!wait_clear(port + P_TASK, ST_BSY | ST_DRQ, US_COMMAND)) return false;
	set_bits(port + P_CMD, CMD_START);
	return true;
}

// Вернуть порт в то состояние, в котором его оставил BIOS
static void ahci_release(void) {
	u32 port = active_port;
	if(!port) return;
	active_port = 0;
	if(!port_stop(port)) return;
	mmio_write32(port + P_LIST, saved.list);
	mmio_write32(port + P_LIST_HI, saved.list_hi);
	mmio_write32(port + P_FIS, saved.fis);
	mmio_write32(port + P_FIS_HI, saved.fis_hi);
	clear_errors(port);
	mmio_write32(port + P_IRQ_EN, saved.irq_en);
	if(saved.cmd & CMD_START) port_start(port);
}

// Забрать порт себе: отдать контроллеру наши буферы
static bool port_take(u32 port) {
	if(active_port == port) return true;
	ahci_release();

	saved.cmd = mmio_read32(port + P_CMD);
	if(!port_stop(port)) return false;
	saved.list    = mmio_read32(port + P_LIST);
	saved.list_hi = mmio_read32(port + P_LIST_HI);
	saved.fis     = mmio_read32(port + P_FIS);
	saved.fis_hi  = mmio_read32(port + P_FIS_HI);
	saved.irq_en  = mmio_read32(port + P_IRQ_EN);
	active_port = port;

	mmio_write32(port + P_IRQ_EN, 0);   // работаем опросом
	mmio_write32(port + P_LIST, (u32)list);
	mmio_write32(port + P_LIST_HI, 0);
	mmio_write32(port + P_FIS, (u32)fis_area);
	mmio_write32(port + P_FIS_HI, 0);
	clear_errors(port);
	return port_start(port);
}

// После ошибки порт стоит: перезапустить, а зависший диск ещё и сбросить (COMRESET)
static bool port_recover(u32 port) {
	port_stop(port);
	if(mmio_read32(port + P_TASK) & (ST_BSY | ST_DRQ)) {
		u32 ctl = mmio_read32(port + P_LINKCTL) & ~0xF;
		mmio_write32(port + P_LINKCTL, ctl | 1);
		pause_us(2000);
		mmio_write32(port + P_LINKCTL, ctl);
		for(u32 ms = 0; ms < 1000 && (mmio_read32(port + P_LINK) & 0xF) != 3; ms++) pause_us(1000);
	}
	clear_errors(port);
	return port_start(port);
}

// Одна команда на 512 байт через dma_buf
static int command(u32 port, u8 cmd, u8 device, u32 lba, bool write) {
	memset(&table, 0, sizeof(table));
	table.fis[0]  = 0x27;       // пакет от контроллера к диску
	table.fis[1]  = 0x80;       // в нём команда
	table.fis[2]  = cmd;
	table.fis[4]  = lba;
	table.fis[5]  = lba >> 8;
	table.fis[6]  = lba >> 16;
	table.fis[7]  = device;
	table.fis[8]  = lba >> 24;  // этот байт читают только команды LBA48
	table.fis[12] = 1;          // один сектор
	table.data      = (u32)dma_buf;
	table.data_size = sizeof(dma_buf) - 1;

	memset(&list[0], 0, sizeof(list[0]));
	list[0].flags     = 5 | (write ? 1 << 6 : 0);   // длина пакета 5 двойных слов
	list[0].prd_count = cmd != ATA_FLUSH;   // у этой команды нет данных
	list[0].table     = (u32)&table;

	clear_errors(port);
	asm volatile("" : : : "memory");   // всё должно лежать в памяти до старта
	mmio_write32(port + P_ISSUE, 1);

	for(u32 us = 0; mmio_read32(port + P_ISSUE) & 1; us++) {
		if(mmio_read32(port + P_IRQ) & IRQ_ERRORS) break;
		if(us == US_COMMAND) return DISK_ERROR;
		pause_us(1);
	}
	asm volatile("" : : : "memory");

	u32 task = mmio_read32(port + P_TASK);
	if(!(mmio_read32(port + P_IRQ) & IRQ_ERRORS) && !(task & (ST_BSY | ST_DRQ | ST_DF | ST_ERR))) return 0;
	u8 err = task >> 8;
	return err ? err : DISK_ERROR;
}

static int transfer(u32 port, u32 lba, bool write) {
	if(lba >= 0x0FFFFFFF)   // дальше 28-битного адреса нужен LBA48
		return command(port, write ? ATA_WRITE_DMA_EXT : ATA_READ_DMA_EXT, 0x40, lba, write);
	return command(port, write ? ATA_WRITE_DMA : ATA_READ_DMA, 0x40 | (lba >> 24), lba, write);
}

static int ahci_access(u8 disk, u32 lba, void *buf, bool write) {
	if(disk >= disk_count || lba >= disks[disk].sectors) return DISK_ERROR;
	u32 port = disks[disk].port;

	u32 flags = irq_off();
	int err = DISK_ERROR;
	bool ready = port_take(port);
	if(write) memcpy(dma_buf, buf, sizeof(dma_buf));
	if(ready) err = transfer(port, lba, write);
	// вторая попытка; если порт так и не отдали, в нём буферы BIOS - не трогаем
	if(err && active_port == port && port_recover(port)) err = transfer(port, lba, write);
	if(!err && !write) memcpy(buf, dma_buf, sizeof(dma_buf));
	irq_back(flags);
	return err;
}

static int ahci_read(u8 disk, u32 lba, void *buf) {
	return ahci_access(disk, lba, buf, false);
}

static int ahci_write(u8 disk, u32 lba, const void *buf) {
	return ahci_access(disk, lba, (void*)buf, true);
}

static u32 ahci_sectors(u8 disk) {
	return disk < disk_count ? disks[disk].sectors : 0;
}

// Диск дописывает то, что держал у себя в памяти. На это ему дают до 30 секунд
static void ahci_off(u8 disk) {
	u32 port = disks[disk].port;
	u32 flags = irq_off();
	if(port_take(port) && command(port, ATA_FLUSH, 0, 0, false) == DISK_ERROR)
		wait_clear(port + P_ISSUE, 1, 25000000);
	irq_back(flags);
}

/* ---------- поиск ---------- */

static void add_port(u32 port) {
	if(disk_count == MAX_DISKS) return;
	if((mmio_read32(port + P_LINK) & 0xF) != 3) return;   // к порту ничего не подключено
	if(mmio_read32(port + P_SIG) == SIG_ATAPI) return;    // CD-ROM
	if(!port_take(port) || command(port, ATA_IDENTIFY, 0, 0, false)) return;
	u32 sectors = ata_id_sectors((const u16*)dma_buf);
	if(sectors) disks[disk_count++] = {port, sectors};
}

static void add_controller(const pci_dev &dev) {
	if(dev.prog_if != 1) return;   // SATA, но не AHCI
	u32 base = pci_read(dev.bus, dev.slot, dev.func, 0x24) & ~0xFFF;
	if(!base) return;
	// Разрешить контроллеру отвечать по адресам памяти и самому писать в память
	u32 cmd = pci_read(dev.bus, dev.slot, dev.func, 0x04) & 0xFFFF;
	pci_write(dev.bus, dev.slot, dev.func, 0x04, cmd | 0x06);

	if(!(mmio_read32(base + H_CTL) & CTL_AHCI_EN)) mmio_write32(base + H_CTL, CTL_AHCI_EN);
	if((mmio_read32(base + H_CAP2) & CAP2_BOH) && (mmio_read32(base + H_BOHC) & BOHC_BIOS)) {
		set_bits(base + H_BOHC, BOHC_OS);
		wait_clear(base + H_BOHC, BOHC_BIOS, 2000000);
	}

	u32 ports = mmio_read32(base + H_PORTS);
	for(u32 n = 0; n < 32; n++) if(ports & (1u << n)) add_port(base + 0x100 + n * 0x80);
}

static u8 ahci_probe(void) {
	u32 flags = irq_off();
	disk_count = 0;
	pci_each(0x0106, add_controller);
	irq_back(flags);
	return disk_count;
}

const disk_driver ahci_driver = {ahci_probe, ahci_read, ahci_write, ahci_sectors, ahci_off, ahci_release, false};
