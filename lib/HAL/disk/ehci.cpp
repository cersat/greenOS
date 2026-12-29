#include "usb.h"
#include "../../string.h"

#define MAX_HOSTS 4

// Регистры возможностей (от BAR0)
#define C_PARAMS  0x04
#define C_CPARAMS 0x08
// Рабочие регистры (от BAR0 + длина первых)
#define O_CMD     0x00
#define O_STATUS  0x04
#define O_IRQ     0x08
#define O_SEGMENT 0x10
#define O_ASYNC   0x18
#define O_CONFIG  0x40
#define O_PORT    0x44

#define CMD_RUN   (1 << 0)
#define CMD_RESET (1 << 1)
#define CMD_ASYNC (1 << 5)

#define STS_FATAL  (1 << 4)
#define STS_HALTED (1 << 12)
#define STS_ASYNC  (1 << 15)

#define PORT_CONNECTED (1 << 0)
#define PORT_ENABLED   (1 << 2)
#define PORT_CHANGES   0x2A       // гасятся записью единицы
#define PORT_RESET     (1 << 8)
#define PORT_LINE      (3 << 10)
#define PORT_LINE_LOW  (1 << 10)  // так на линии выглядит устройство 1.5 Мбит
#define PORT_POWER     (1 << 12)
#define PORT_COMPANION (1 << 13)  // порт отдан контроллеру USB 1

#define TD_ACTIVE 0x80
#define TD_HALTED 0x40
#define TD_BABBLE 0x10
#define TD_CERR   (3 << 10)
#define PID_OUT   0
#define PID_IN    1
#define PID_SETUP 2
#define LAST      1               // "дальше ничего нет" в указателях

// Хвосты _hi есть только у 64-битных контроллеров, но место под них нужно всегда
struct ehci_td {
	volatile u32 next, alt, token;
	u32 page[5], page_hi[5];
	u32 pad[3];
};

struct ehci_queue {
	u32 next, info, caps;
	volatile u32 current;
	volatile u32 td_next, td_alt, td_token;
	u32 page[5], page_hi[5];
	u32 pad[15];
};

// Всё, что читает контроллер, лежит в одной странице
struct ehci_memory {
	ehci_queue queue;
	ehci_td td[3];
	usb_setup setup;
};

class ehci_host : public usb_host {
	u32 op;
	u8  port_count;
	u8  last_address;
	bool dead;
	ehci_memory *mem;
	u8 toggle_in[USB_DEVICES], toggle_out[USB_DEVICES];

	u32 port_reg(u8 port) { return op + O_PORT + (port - 1) * 4; }

	// Запись в порт без случайного гашения флагов и выключения порта
	void port_write(u8 port, u32 set, u32 clear) {
		mmio_write32(port_reg(port), (mmio_read32(port_reg(port)) & ~(PORT_CHANGES | clear)) | set);
	}

	bool wait(u32 reg, u32 mask, u32 value, u32 ms) {
		hal_timer t = timer_ms(ms);
		while((mmio_read32(reg) & mask) != value) if(timer_done(t)) return false;
		return true;
	}

	bool async(bool on) {
		u32 cmd = mmio_read32(op + O_CMD) & ~CMD_ASYNC;
		mmio_write32(op + O_CMD, on ? cmd | CMD_ASYNC : cmd);
		return wait(op + O_STATUS, STS_ASYNC, on ? STS_ASYNC : 0, 100);
	}

	void fill_td(u8 n, u8 pid, void *data, u32 length, u32 toggle, bool last) {
		ehci_td &td = mem->td[n];
		memset(&td, 0, sizeof(td));
		td.next = last ? LAST : (u32)&mem->td[n + 1];
		td.alt = LAST;
		td.page[0] = (u32)data;
		for(u32 i = 1; i < 5; i++) td.page[i] = ((u32)data & ~(PAGE - 1)) + i * PAGE;
		td.token = toggle << 31 | length << 16 | TD_CERR | pid << 8 | TD_ACTIVE;
	}

	// Прогнать первые count заданий. Очередь на время подготовки выключена
	// целиком, поэтому контроллер не увидит её наполовину заполненной
	int run(usb_device &dev, u8 endpoint, u16 mps, u8 count, u32 ms) {
		if(dead) return USB_ERROR;
		bool control = endpoint == 0;
		ehci_queue &q = mem->queue;
		memset(&q, 0, sizeof(q));
		q.next = (u32)&q | 2;
		q.info = dev.address | endpoint << 8 | (u32)mps << 16 | 1 << 15 | 1 << 14;   // голова списка, чётность из задания
		if(dev.speed == USB_HIGH) q.info |= 2 << 12;
		else {
			if(dev.speed == USB_LOW) q.info |= 1 << 12;
			if(control) q.info |= 1 << 27;
		}
		q.caps = 1u << 30;
		if(dev.tt_hub) q.caps |= (u32)dev.tt_port << 23 | (u32)dev.tt_hub->address << 16;
		q.td_next = (u32)&mem->td[0];
		q.td_alt = LAST;

		mmio_write32(op + O_ASYNC, (u32)&q);
		asm volatile("" : : : "memory");
		bool late = !async(true);
		hal_timer t = timer_ms(ms);
		u32 token = 0;
		for(u8 n = 0; n < count && !late; ) {
			token = mem->td[n].token;
			if(token & TD_ACTIVE) {
				if(mmio_read32(op + O_STATUS) & (STS_FATAL | STS_HALTED)) dead = true;
				late = dead || timer_done(t);
			}
			else if(token & TD_HALTED) break;
			else n++;
		}
		if(!async(false)) dead = true;   // контроллер ещё держит нашу память
		asm volatile("" : : : "memory");
		if(late || dead) return USB_ERROR;
		if(!(token & TD_HALTED)) return 0;
		return (token & TD_CERR) && !(token & TD_BABBLE) ? USB_STALL : USB_ERROR;
	}

	u32 left(u8 n) { return mem->td[n].token >> 16 & 0x7FFF; }

public:
	bool start(u32 base, const pci_dev &dev);

	void stop(void) override {
		mmio_write32(op + O_CMD, mmio_read32(op + O_CMD) & ~CMD_RUN);
		wait(op + O_STATUS, STS_HALTED, STS_HALTED, 100);
		mmio_write32(op + O_CMD, CMD_RESET);
		pause_ms(2);
		wait(op + O_CMD, CMD_RESET, 0, 1000);
	}

	u8 ports(void) override { return port_count; }

	bool connected(u8 port) override {
		u32 st = mmio_read32(port_reg(port));
		return !dead && st != U32_MAX && (st & (PORT_CONNECTED | PORT_COMPANION)) == PORT_CONNECTED;
	}

	u8 reset_port(u8 port) override {
		u32 st = mmio_read32(port_reg(port));
		if(!(st & PORT_ENABLED) && (st & PORT_LINE) == PORT_LINE_LOW) {
			port_write(port, PORT_COMPANION, 0);
			return 0;
		}
		port_write(port, PORT_RESET, PORT_ENABLED);
		pause_ms(55);
		port_write(port, 0, PORT_RESET);
		if(!wait(port_reg(port), PORT_RESET, 0, 20)) return 0;
		pause_ms(20);
		st = mmio_read32(port_reg(port));
		port_write(port, PORT_CHANGES, 0);
		if(!(st & PORT_CONNECTED)) return 0;
		if(st & PORT_ENABLED) return USB_HIGH;
		port_write(port, PORT_COMPANION, 0);   // не USB 2: это работа контроллера USB 1
		return 0;
	}

	bool open(usb_device &dev) override {
		dev.address = 0;
		usb_setup set = {0, 5, (u16)(last_address + 1), 0, 0};
		if(last_address == 127 || control(dev, set, nullptr) < 0) return false;
		dev.address = ++last_address;
		pause_ms(10);
		return true;
	}

	void close(usb_device &) override {}
	bool update_mps0(usb_device &) override { return true; }
	bool setup_hub(usb_device &, u8, u8) override { return true; }

	bool setup_bulk(usb_device &dev) override {
		return restart_bulk(dev, true) && restart_bulk(dev, false);
	}

	bool restart_bulk(usb_device &dev, bool in) override {
		(in ? toggle_in : toggle_out)[dev.id] = 0;
		return true;
	}

	int control(usb_device &dev, const usb_setup &setup, void *data) override {
		bool in = setup.type & 0x80;
		u8 n = 0;
		memcpy(&mem->setup, &setup, sizeof(setup));
		fill_td(n++, PID_SETUP, &mem->setup, sizeof(setup), 0, false);
		if(setup.length) fill_td(n++, in ? PID_IN : PID_OUT, data, setup.length, 1, false);
		fill_td(n++, in && setup.length ? PID_OUT : PID_IN, nullptr, 0, 1, true);
		int err = run(dev, 0, dev.mps0, n, 5000);
		if(err) return err;
		return setup.length ? setup.length - left(1) : 0;
	}

	int bulk(usb_device &dev, bool in, void *data, u32 length) override {
		u8 &toggle = (in ? toggle_in : toggle_out)[dev.id];
		fill_td(0, in ? PID_IN : PID_OUT, data, length, toggle, true);
		int err = run(dev, in ? dev.in : dev.out, in ? dev.in_mps : dev.out_mps, 1, 10000);
		toggle = mem->queue.td_token >> 31;
		return err ? err : length - left(0);
	}
};

// Забрать контроллер у BIOS и выключить его SMI
static void take_from_bios(const pci_dev &dev, u8 cap) {
	for(u8 i = 0; cap >= 0x40 && i < 16; i++) {
		u32 legacy = pci_read(dev.bus, dev.slot, dev.func, cap);
		if((legacy & 0xFF) == 1) {
			pci_write(dev.bus, dev.slot, dev.func, cap, legacy | 1 << 24);
			hal_timer t = timer_ms(1000);
			while((legacy = pci_read(dev.bus, dev.slot, dev.func, cap)) & 1 << 16)
				if(timer_done(t)) {   // BIOS не отвечает - забираем силой
					pci_write(dev.bus, dev.slot, dev.func, cap, (legacy & ~(1 << 16)) | 1 << 24);
					break;
				}
			pci_write(dev.bus, dev.slot, dev.func, cap + 4, 0xE0000000);   // SMI выключить, флаги погасить
		}
		cap = legacy >> 8;
	}
}

bool ehci_host::start(u32 base, const pci_dev &dev) {
	u32 first = mmio_read32(base);
	if(first == U32_MAX) return false;
	op = base + (first & 0xFF);
	u32 params  = mmio_read32(base + C_PARAMS);
	u32 cparams = mmio_read32(base + C_CPARAMS);
	port_count = params & 0xF;
	last_address = 0;
	dead = false;
	mem = (ehci_memory*)usb_pages(1);
	if(!mem) return false;

	take_from_bios(dev, cparams >> 8);

	// Сбрасывать можно только остановленный контроллер
	mmio_write32(op + O_IRQ, 0);
	mmio_write32(op + O_CMD, mmio_read32(op + O_CMD) & ~(CMD_RUN | 0x70));
	if(!wait(op + O_STATUS, STS_HALTED, STS_HALTED, 100)) return false;
	mmio_write32(op + O_CMD, CMD_RESET);
	if(!wait(op + O_CMD, CMD_RESET, 0, 1000)) return false;

	if(cparams & 1) mmio_write32(op + O_SEGMENT, 0);
	mmio_write32(op + O_IRQ, 0);
	mmio_write32(op + O_CMD, mmio_read32(op + O_CMD) | CMD_RUN);
	if(!wait(op + O_STATUS, STS_HALTED, 0, 100)) return false;
	mmio_write32(op + O_CONFIG, 1);   // все порты сюда, а не контроллерам USB 1
	mmio_read32(op + O_CONFIG);
	pause_ms(5);
	if(params & 1 << 4) for(u8 p = 1; p <= port_count; p++) port_write(p, PORT_POWER, 0);
	return true;
}

usb_host *ehci_start(const pci_dev &dev) {
	static ehci_host hosts[MAX_HOSTS];
	static u8 used = 0;
	u32 base = pci_memory(dev);
	if(used == MAX_HOSTS || !base || !hosts[used].start(base, dev)) return nullptr;
	return &hosts[used++];
}
