#include "usb.h"
#include "../hal-boot.h"
#include "../../string.h"

#define MAX_HOSTS  8
#define MAX_DISKS  8
#define MAX_LUNS   4
#define POOL_PAGES 256   // 1 МБ, больше всего просят для себя контроллеры xHCI
#define TRIES      3

#define CLASS_STORAGE 8
#define CLASS_HUB     9

// Запросы хабу
#define HUB_SET_RESET    4
#define HUB_SET_POWER    8
#define HUB_CLEAR_CONN   16
#define HUB_CLEAR_RESET  20
#define HUB_ST_CONNECTED (1 << 0)
#define HUB_ST_ENABLED   (1 << 1)
#define HUB_ST_LOW       (1 << 9)
#define HUB_ST_HIGH      (1 << 10)
#define HUB_CH_RESET     (1 << 20)

struct usb_disk {
	usb_device *dev;
	u8  lun;
	u32 sectors;
};

struct command_block {    // так SCSI-команда едет к флешке
	u32 signature, tag, length;
	u8  flags, lun, size;
	u8  scsi[16];
} __attribute__((packed));

struct command_status {   // а так возвращается ответ
	u32 signature, tag, rest;
	u8  status;
} __attribute__((packed));

void Cpanic(const char *err) __attribute__((noreturn));

static u8 pool[POOL_PAGES * PAGE] __attribute__((aligned(PAGE)));
static u32 pool_used = 0;

// Буферы обмена: каждый целиком внутри одной страницы
static u8 info[1024]          __attribute__((aligned(1024)));
static u8 sector[512]         __attribute__((aligned(512)));
static command_block cbw      __attribute__((aligned(64)));
static command_status csw     __attribute__((aligned(64)));

static usb_host *hosts[MAX_HOSTS];
static u8 host_count = 0;
static usb_device devices[USB_DEVICES];
static usb_disk disks[MAX_DISKS];
static u8 disk_count = 0;
static bool touched = false;   // контроллер уже отобран у BIOS

u8 *usb_pages(u32 count) {
	if(count > POOL_PAGES - pool_used) return nullptr;
	u8 *p = pool + pool_used * PAGE;
	pool_used += count;
	return p;
}

/* ---------- запросы к устройству ---------- */

static int request(usb_device &dev, u8 type, u8 req, u16 value, u16 index, void *data = nullptr, u16 length = 0) {
	usb_setup setup = {type, req, value, index, length};
	return dev.host->control(dev, setup, data);
}

static int descriptor(usb_device &dev, u8 kind, u16 length) {
	memset(info, 0, sizeof(info));
	return request(dev, 0x80, 6, kind << 8, 0, info, length);
}

/* ---------- флешка: команды SCSI поверх bulk ---------- */

static bool clear_halt(usb_device &dev, bool in) {
	int err = request(dev, 0x02, 1, 0, in ? dev.in | 0x80 : dev.out);
	return dev.host->restart_bulk(dev, in) && err >= 0;
}

// Флешка и мы запутались, кто что ждёт: начать обмен с начала
static void storage_reset(usb_device &dev) {
	request(dev, 0x21, 0xFF, 0, dev.interface);
	pause_ms(20);
	clear_halt(dev, true);
	clear_halt(dev, false);
}

// 0 = успех, 1 = команда отклонена (причину скажет REQUEST SENSE), -1 = обмен сорвался
static int scsi(const usb_disk &d, const u8 *cmd, u8 size, void *data, u32 length, bool write) {
	static u32 tag = 0;
	usb_device &dev = *d.dev;
	memset(&cbw, 0, sizeof(cbw));
	cbw.signature = 0x43425355;
	cbw.tag = ++tag;
	cbw.length = length;
	cbw.flags = write || !length ? 0 : 0x80;
	cbw.lun = d.lun;
	cbw.size = size;
	memcpy(cbw.scsi, cmd, size);
	if(dev.host->bulk(dev, false, &cbw, sizeof(cbw)) != sizeof(cbw)) {
		storage_reset(dev);
		return -1;
	}

	int moved = 0;
	if(length) {
		moved = dev.host->bulk(dev, !write, data, length);
		if(moved == USB_STALL) clear_halt(dev, !write);   // нормальный отказ: ответ всё равно придёт
		else if(moved < 0) {
			storage_reset(dev);
			return -1;
		}
	}

	int got = 0;
	for(u8 i = 0; i < 2 && got <= 0; i++) {   // первую попытку флешка имеет право сорвать
		memset(&csw, 0, sizeof(csw));
		got = dev.host->bulk(dev, true, &csw, sizeof(csw));
		if(got == USB_STALL) clear_halt(dev, true);
		else if(got < 0) break;
	}
	if(got != sizeof(csw) || csw.signature != 0x53425355 || csw.tag != tag || csw.status > 1) {
		storage_reset(dev);
		return -1;
	}
	if(csw.status) return 1;
	return moved == (int)length ? 0 : 1;
}

// Причина отказа: старший байт - вид, дальше уточнение (ASC). 0 = не узнать
static u32 sense(const usb_disk &d) {
	u8 cmd[6] = {0x03, 0, 0, 0, 18, 0};
	memset(info, 0, 18);
	if(scsi(d, cmd, sizeof(cmd), info, 18, false) < 0) return 0;
	return (info[2] & 0xF) << 8 | info[12];
}

static u32 big_endian(const u8 *p) {
	return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

// Дождаться готовности и узнать размер
static bool storage_start(usb_disk &d) {
	u8 inquiry[6] = {0x12, 0, 0, 0, 36, 0};
	if(scsi(d, inquiry, sizeof(inquiry), info, 36, false) < 0
	   && scsi(d, inquiry, sizeof(inquiry), info, 36, false) < 0) return false;
	if(info[0] & 0x1F) return false;   // не диск, например виртуальный CD с драйверами

	u8 ready[6] = {0};
	hal_timer t = timer_ms(8000);
	for(int err; (err = scsi(d, ready, sizeof(ready), nullptr, 0, false)); ) {
		if(err > 0 && (sense(d) & 0xFF) == 0x3A) return false;   // пустой картридер
		if(timer_done(t)) return false;
		pause_ms(50);
	}

	u8 capacity[10] = {0x25};
	for(u8 i = 0; i < TRIES; i++) {
		if(scsi(d, capacity, sizeof(capacity), info, 8, false)) {
			sense(d);
			continue;
		}
		if(big_endian(info + 4) != 512) return false;
		d.sectors = big_endian(info);
		if(d.sectors != U32_MAX) d.sectors++;   // пришёл номер последнего сектора
		return true;
	}
	return false;
}

/* ---------- знакомство с устройством ---------- */

static void add_device(usb_host *host, usb_device *hub, u8 port);

// Состояние порта хаба: младшие 16 бит - что сейчас, старшие - что изменилось
static u32 hub_status(usb_device &hub, u8 port) {
	memset(info, 0, 4);
	if(request(hub, 0xA3, 0, 0, port, info, 4) < 4) return 0;
	return *(u32*)info;
}

static u8 hub_reset_port(usb_device &hub, u8 port) {
	if(request(hub, 0x23, 3, HUB_SET_RESET, port) < 0) return 0;
	hal_timer t = timer_ms(800);
	u32 st;
	do {
		pause_ms(10);
		st = hub_status(hub, port);
	} while(!(st & HUB_CH_RESET) && !timer_done(t));
	request(hub, 0x23, 1, HUB_CLEAR_RESET, port);
	pause_ms(20);
	if((st & (HUB_ST_CONNECTED | HUB_ST_ENABLED)) != (HUB_ST_CONNECTED | HUB_ST_ENABLED)) return 0;
	if(hub.speed == USB_SUPER) return USB_SUPER;
	return st & HUB_ST_HIGH ? USB_HIGH : st & HUB_ST_LOW ? USB_LOW : USB_FULL;
}

static void hub_start(usb_device &hub) {
	bool super = hub.speed == USB_SUPER;
	memset(info, 0, 16);
	if(request(hub, 0xA0, 6, (super ? 0x2A : 0x29) << 8, 0, info, super ? 12 : 9) < 7) return;
	u8 count = info[2] > 15 ? 15 : info[2];
	u8 think_time = info[3] >> 5 & 3;
	u32 power_ms = info[5] * 2;
	if(!hub.host->setup_hub(hub, count, think_time)) return;
	if(super) request(hub, 0x20, 12, hub.depth, 0);   // хабу USB 3 нужно знать, какой он по счёту

	for(u8 p = 1; p <= count; p++) request(hub, 0x23, 3, HUB_SET_POWER, p);
	pause_ms(power_ms + 200);
	for(u8 p = 1; p <= count; p++) {
		if(!(hub_status(hub, p) & HUB_ST_CONNECTED)) continue;
		request(hub, 0x23, 1, HUB_CLEAR_CONN, p);
		add_device(hub.host, &hub, p);
	}
}

static void storage_found(usb_device &dev) {
	u8 luns = 0;
	info[0] = 0;
	if(request(dev, 0xA1, 0xFE, 0, dev.interface, info, 1) == 1) luns = info[0];   // отказ = диск один
	if(luns >= MAX_LUNS) luns = MAX_LUNS - 1;
	for(u8 lun = 0; lun <= luns && disk_count < MAX_DISKS; lun++) {
		usb_disk d = {&dev, lun, 0};
		if(storage_start(d)) disks[disk_count++] = d;
	}
}

// Разобрать описание устройства, включить его и передать дальше по классу
static bool configure(usb_device &dev, u8 device_class) {
	if(descriptor(dev, 2, 9) < 9) return false;
	u32 total = info[2] | info[3] << 8;
	if(total > sizeof(info)) total = sizeof(info);
	int got = descriptor(dev, 2, total);
	if(got < 9) return false;
	u8 config = info[5];

	bool storage = false;
	u8 *burst = nullptr;
	dev.in = dev.out = 0;
	for(int i = 0; i + 2 <= got && info[i] >= 2 && i + info[i] <= got; i += info[i]) {
		const u8 *d = &info[i];
		if(d[1] == 4 && d[0] >= 9) {          // интерфейс
			if(dev.in && dev.out) break;
			storage = d[5] == CLASS_STORAGE && d[6] == 6 && d[7] == 0x50 && !d[3];
			dev.interface = d[2];
			dev.in = dev.out = 0;
			burst = nullptr;
		}
		if(d[1] == 5 && d[0] >= 7 && storage && (d[3] & 3) == 2) {   // точка bulk
			bool in = d[2] & 0x80;
			(in ? dev.in : dev.out) = d[2] & 0xF;
			(in ? dev.in_mps : dev.out_mps) = (d[4] | d[5] << 8) & 0x7FF;
			burst = in ? &dev.in_burst : &dev.out_burst;
			*burst = 0;
		}
		if(d[1] == 0x30 && burst) {           // добавка USB 3 к предыдущей точке
			*burst = d[2];
			burst = nullptr;
		}
	}

	bool hub = device_class == CLASS_HUB;
	storage = dev.in && dev.out;
	if(!hub && !storage) return true;         // клавиатура, камера: не наше дело
	if(request(dev, 0x00, 9, config, 0) < 0) return false;
	pause_ms(10);
	if(hub) hub_start(dev);
	else if(dev.host->setup_bulk(dev)) storage_found(dev);
	else return false;
	return true;
}

static bool meet(usb_device &dev) {
	if(!dev.host->open(dev)) return false;
	// Размер пакета лежит в первых 8 байтах, до этого он известен только примерно
	if(descriptor(dev, 1, 8) < 8) return false;
	u16 mps = dev.speed == USB_SUPER ? 1 << info[7] : info[7];
	if(mps != dev.mps0) {
		if(mps != 8 && mps != 16 && mps != 32 && mps != 64 && mps != 512) return false;
		dev.mps0 = mps;
		if(!dev.host->update_mps0(dev)) return false;
	}
	if(descriptor(dev, 1, 18) < 18) return false;
	return configure(dev, info[4]);
}

static void add_device(usb_host *host, usb_device *hub, u8 port) {
	if(hub && hub->depth == 5) return;   // глубже USB не разрешает
	u8 id = 0;
	while(id < USB_DEVICES && devices[id].host) id++;
	if(id == USB_DEVICES) return;
	usb_device &dev = devices[id];

	for(u8 i = 0; i < TRIES; i++) {
		if(i) pause_ms(200);
		u8 speed = hub ? hub_reset_port(*hub, port) : host->reset_port(port);
		if(!speed) {
			if(!hub && !host->connected(port)) return;   // вынули или отдали контроллеру USB 1
			continue;
		}
		dev = {};
		dev.host = host;
		dev.id = id;
		dev.speed = speed;
		dev.mps0 = speed == USB_SUPER ? 512 : speed == USB_HIGH ? 64 : 8;
		dev.root_port = port;
		if(hub) {
			dev.root_port = hub->root_port;
			dev.depth = hub->depth + 1;
			dev.route = hub->route | (u32)port << hub->depth * 4;
			if(speed == USB_FULL || speed == USB_LOW) {
				bool here = hub->speed == USB_HIGH;
				dev.tt_hub = here ? hub : hub->tt_hub;
				dev.tt_port = here ? port : hub->tt_port;
			}
		}
		if(meet(dev)) return;
		host->close(dev);
		dev.host = nullptr;
	}
}

/* ---------- драйвер диска ---------- */

static void add_controller(const pci_dev &dev, u8 kind, usb_host *(*start)(const pci_dev &dev)) {
	if(dev.prog_if != kind || host_count == MAX_HOSTS) return;
	// Разрешить контроллеру память и DMA, запретить прерывания
	u32 cmd = pci_read(dev.bus, dev.slot, dev.func, 0x04) & 0xFFFF;
	pci_write(dev.bus, dev.slot, dev.func, 0x04, cmd | 0x406);
	usb_host *host = start(dev);
	if(host) hosts[host_count++] = host;
	touched = true;
}

static u8 usb_probe(void) {
	// Сначала xHCI: на Intel он забирает разъёмы у EHCI
	pci_each(0x0C03, [](const pci_dev &d) { add_controller(d, 0x30, xhci_start); });
	pci_each(0x0C03, [](const pci_dev &d) { add_controller(d, 0x20, ehci_start); });
	if(!host_count) return 0;

	// После сброса контроллера флешка появляется не сразу, медленная - через секунды
	static bool seen[MAX_HOSTS][256];
	hal_timer limit = timer_ms(6000), quiet = timer_ms(1500);
	pause_ms(200);
	while(!timer_done(limit)) {
		if(timer_done(quiet) && disk_count) break;
		for(u8 h = 0; h < host_count; h++)
			for(u8 p = 1; p <= hosts[h]->ports(); p++) {
				if(!hosts[h]->connected(p)) {
					seen[h][p] = false;
					continue;
				}
				if(seen[h][p]) continue;
				pause_ms(100);   // контакты в разъёме дребезжат
				if(!hosts[h]->connected(p)) continue;
				seen[h][p] = true;
				add_device(hosts[h], nullptr, p);
				limit = timer_ms(6000);
				quiet = timer_ms(500);
			}
		pause_ms(10);
	}
	return disk_count;
}

static int usb_access(u8 disk, u32 lba, void *buf, bool write) {
	if(disk >= disk_count || lba >= disks[disk].sectors) return DISK_ERROR;
	const usb_disk &d = disks[disk];
	u8 cmd[10] = {(u8)(write ? 0x2A : 0x28), 0,
		(u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, 0, 1, 0};

	u32 flags = irq_off();
	int err = 1;
	for(u8 i = 0; i < TRIES && err; i++) {
		if(write) memcpy(sector, buf, sizeof(sector));
		err = scsi(d, cmd, sizeof(cmd), sector, sizeof(sector), write);
		if(err) sense(d);   // заодно снимает у флешки признак ошибки
	}
	if(!err && !write) memcpy(buf, sector, sizeof(sector));
	irq_back(flags);
	return err ? DISK_ERROR : 0;
}

static int usb_read(u8 disk, u32 lba, void *buf) {
	return usb_access(disk, lba, buf, false);
}

static int usb_write(u8 disk, u32 lba, const void *buf) {
	return usb_access(disk, lba, (void*)buf, true);
}

static u32 usb_sectors(u8 disk) {
	return disk < disk_count ? disks[disk].sectors : 0;
}

static void usb_off(u8 disk) {
	const u8 flush[10] = {0x35};   // SYNCHRONIZE CACHE. Флешки без кеша ответят ошибкой, это нормально
	scsi(disks[disk], flush, sizeof(flush), nullptr, 0, false);
	for(u8 i = 0; i < host_count; i++) hosts[i]->stop();
	// Чипсеты Intel с неусыплённым xHCI через секунду после выключения просыпаются сами
	pci_each(0x0C03, [](const pci_dev &d) {
		if(d.prog_if == 0x30) xhci_ports_back(d);
		if(d.prog_if == 0x30 || d.prog_if == 0x20) pci_sleep(d);
	});
}

// Обратно BIOS контроллеры уже не примет, INT13h с флешкой после нас не работает
static void usb_release(void) {
	if(touched && !boot_uefi()) Cpanic("USB driver did not find the boot disk. Next boot will use BIOS");
}

const disk_driver usb_driver = {usb_probe, usb_read, usb_write, usb_sectors, usb_off, usb_release, true};
