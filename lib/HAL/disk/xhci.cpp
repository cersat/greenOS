#include "usb.h"
#include "../../string.h"

#define MAX_HOSTS 4
#define RING_SIZE  64    // записей по 16 байт, последняя - переход в начало
#define EVENT_SIZE 256
#define MAX_PORTS  64

// Регистры возможностей
#define C_PARAMS1  0x04
#define C_PARAMS2  0x08
#define C_CPARAMS  0x10
#define C_DOORBELL 0x14
#define C_RUNTIME  0x18
// Рабочие
#define O_CMD      0x00
#define O_STATUS   0x04
#define O_PAGESIZE 0x08
#define O_NOTIFY   0x14
#define O_CMDRING  0x18
#define O_CONTEXTS 0x30
#define O_CONFIG   0x38
#define O_PORT     0x400
// Нулевой прерыватель
#define R_IRQ      0x20
#define R_SEGCOUNT 0x28
#define R_SEGTABLE 0x30
#define R_DEQUEUE  0x38

#define CMD_RUN   (1 << 0)
#define CMD_RESET (1 << 1)

#define STS_HALTED    (1 << 0)
#define STS_FATAL     (1 << 2)
#define STS_NOT_READY (1 << 11)
#define STS_INTERNAL  (1 << 12)

#define RING_ABORT   (1 << 2)
#define RING_RUNNING (1 << 3)

#define PORT_CONNECTED  (1 << 0)
#define PORT_ENABLED    (1 << 1)   // запись единицы ВЫКЛЮЧАЕТ порт
#define PORT_RESET      (1 << 4)
#define PORT_POWER      (1 << 9)
#define PORT_LINK_WRITE (1 << 16)
#define PORT_RESET_DONE (1 << 21)
#define PORT_CHANGES    (0x7F << 17)
#define PORT_COLD       (1 << 24)
#define PORT_WARM_RESET (1u << 31)

// Виды записей в кольцах
#define T_NORMAL      1
#define T_SETUP       2
#define T_DATA        3
#define T_STATUS      4
#define T_LINK        6
#define T_ENABLE      9
#define T_DISABLE     10
#define T_ADDRESS     11
#define T_CONFIGURE   12
#define T_EVALUATE    13
#define T_RESET_EP    14
#define T_STOP_EP     15
#define T_SET_DEQUEUE 16
#define T_TRANSFER    32
#define T_COMPLETE    33

#define TRB_CYCLE     (1 << 0)
#define TRB_TOGGLE    (1 << 1)
#define TRB_SHORT     (1 << 2)   // сообщить, если данных меньше
#define TRB_REPORT    (1 << 5)
#define TRB_IMMEDIATE (1 << 6)
#define TRB_IN        (1 << 16)

#define CC_SUCCESS 1
#define CC_STALL   6
#define CC_SHORT   13

struct trb {
	volatile u32 data, data_hi, status, control;
};

struct ring {
	trb *items;
	u32 index, cycle;
};

struct slot_memory {
	u8 *context;    // сюда контроллер пишет состояние устройства
	ring control, in, out;
};

class xhci_host : public usb_host {
	u32 op, runtime, doorbells;
	u32 context_size;   // 32 или 64 байта, зависит от железа
	u8  port_count;
	bool dead;
	bool usb3[MAX_PORTS + 1];
	u8  slot_type[MAX_PORTS + 1];
	u64 *contexts;
	u8  *input;
	ring commands;
	trb *events;
	u32 event_index, event_cycle;
	slot_memory slots[USB_DEVICES];

	bool wait(u32 reg, u32 mask, u32 value, u32 ms) {
		hal_timer t = timer_ms(ms);
		while((mmio_read32(reg) & mask) != value) if(timer_done(t)) return false;
		return true;
	}

	void write64(u32 reg, u32 value) {
		mmio_write32(reg, value);
		mmio_write32(reg + 4, 0);
	}

	/* ---------- кольца ---------- */

	static void ring_reset(ring &r) {
		memset(r.items, 0, RING_SIZE * sizeof(trb));
		r.index = 0;
		r.cycle = 1;
	}

	static u32 ring_position(const ring &r) {
		return (u32)&r.items[r.index] | r.cycle;
	}

	// Бит цикла пишется последним: с этого момента запись принадлежит контроллеру
	static trb *ring_put(ring &r, u32 data, u32 data_hi, u32 status, u32 control) {
		trb *t = &r.items[r.index];
		t->data = data;
		t->data_hi = data_hi;
		t->status = status;
		asm volatile("" : : : "memory");
		t->control = control | r.cycle;
		if(++r.index == RING_SIZE - 1) {
			trb *link = &r.items[r.index];
			link->data = (u32)r.items;
			link->data_hi = 0;
			link->status = 0;
			asm volatile("" : : : "memory");
			link->control = T_LINK << 10 | TRB_TOGGLE | r.cycle;
			r.index = 0;
			r.cycle ^= 1;
		}
		return t;
	}

	void ring_doorbell(u32 slot, u32 target) {
		asm volatile("" : : : "memory");
		mmio_write32(doorbells + slot * 4, target);
		mmio_read32(doorbells + slot * 4);   // вытолкнуть запись из очереди моста
	}

	bool next_event(trb &out) {
		trb *e = &events[event_index];
		if((e->control & TRB_CYCLE) != event_cycle) return false;
		asm volatile("" : : : "memory");
		out.data = e->data;
		out.data_hi = e->data_hi;
		out.status = e->status;
		out.control = e->control;
		if(++event_index == EVENT_SIZE) {
			event_index = 0;
			event_cycle ^= 1;
		}
		write64(runtime + R_DEQUEUE, (u32)&events[event_index] | 1 << 3);
		return true;
	}

	bool broken(void) {
		if(mmio_read32(op + O_STATUS) & (STS_FATAL | STS_INTERNAL | STS_HALTED)) dead = true;
		return dead;
	}

	// Команда контроллеру. Возвращает код завершения, 0 = не дождались
	u8 command(u32 data, u32 control, u8 *slot = nullptr) {
		if(dead) return 0;
		trb *sent = ring_put(commands, data, 0, 0, control);
		ring_doorbell(0, 0);
		if(u8 code = command_result(sent, slot, 5000)) return code;
		if(dead) return 0;
		// Устройство молчит: отменить команду, чтобы не застряли следующие
		write64(op + O_CMDRING, RING_ABORT);
		if(!wait(op + O_CMDRING, RING_RUNNING, 0, 5000)) dead = true;
		command_result(sent, slot, 10);
		return 0;
	}

	u8 command_result(const trb *sent, u8 *slot, u32 ms) {
		hal_timer t = timer_ms(ms);
		for(;;) {
			trb e;
			if(next_event(e)) {
				if((e.control >> 10 & 0x3F) != T_COMPLETE || e.data != (u32)sent) continue;
				if(slot) *slot = e.control >> 24;
				return e.status >> 24;
			}
			if(broken() || timer_done(t)) return 0;
		}
	}

	/* ---------- описания устройства ---------- */

	u32 *context(u8 *base, u32 n) { return (u32*)(base + n * context_size); }
	u32 *input_context(u32 n) { return context(input, n + 1); }   // первым идёт список изменений

	void input_begin(u32 drop, u32 add) {
		memset(input, 0, PAGE);
		context(input, 0)[0] = drop;
		context(input, 0)[1] = add;
	}

	// Описание устройства берём то, что записал сам контроллер
	void input_copy_slot(usb_device &dev) {
		memcpy(input_context(0), slots[dev.id].context, 16);
	}

	void input_endpoint(u32 n, u32 type, u16 mps, u8 burst, const ring &r) {
		u32 *ep = input_context(n);
		ep[1] = 3 << 1 | type << 3 | (u32)burst << 8 | (u32)mps << 16;   // 3 попытки на ошибку
		ep[2] = ring_position(r);
		ep[4] = type == 4 ? 8 : 512;
	}

	static u32 endpoint_index(usb_device &dev, bool in) {
		return in ? dev.in * 2 + 1 : dev.out * 2;
	}

	// После ошибки точка стоит, после таймаута ещё работает. Какой случай наш,
	// контроллер знает лучше: лишнюю команду он просто отвергнет
	void recover(usb_device &dev, u32 n, ring &r) {
		u32 target = (u32)dev.address << 24 | n << 16;
		if(command(0, target | T_RESET_EP << 10) != CC_SUCCESS) command(0, target | T_STOP_EP << 10);
		command(ring_position(r), target | T_SET_DEQUEUE << 10);
	}

	// Ждёт запись last. data - запись с данными, за ней следим из-за коротких ответов
	int transfer(usb_device &dev, u32 n, ring &r, const trb *data, const trb *last, u32 length, u32 ms) {
		ring_doorbell(dev.address, n);
		hal_timer t = timer_ms(ms);
		u32 rest = 0;
		int result = USB_ERROR;
		for(;;) {
			trb e;
			if(next_event(e)) {
				if((e.control >> 10 & 0x3F) != T_TRANSFER) continue;
				if(e.control >> 24 != dev.address || (e.control >> 16 & 0x1F) != n) continue;
				u8 code = e.status >> 24;
				if(code == CC_SUCCESS || code == CC_SHORT) {
					if(e.data == (u32)data) rest = e.status & 0xFFFFFF;
					if(e.data == (u32)last) return length - rest;
					continue;
				}
				if(code == CC_STALL) result = USB_STALL;
				break;
			}
			if(broken()) return USB_ERROR;
			if(timer_done(t)) break;
		}
		recover(dev, n, r);
		return result;
	}

	u32 port_reg(u8 port) { return op + O_PORT + (port - 1) * 0x10; }

	// Запись в порт, которая не выключит его и не погасит флаги случайно
	void port_write(u8 port, u32 bits) {
		u32 keep = mmio_read32(port_reg(port)) & ~(PORT_ENABLED | PORT_RESET | PORT_LINK_WRITE | PORT_CHANGES | PORT_WARM_RESET);
		mmio_write32(port_reg(port), keep | bits);
	}

	bool port_reset(u8 port, u32 how) {
		port_write(port, PORT_CHANGES);
		port_write(port, how);
		bool done = wait(port_reg(port), PORT_RESET_DONE, PORT_RESET_DONE, 1000);
		port_write(port, PORT_CHANGES);
		return done;
	}

	void take_from_bios(u32 cap);
	void read_protocol(u32 cap);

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
		if(dead || st == U32_MAX) return false;
		u32 link = st >> 5 & 0xF;
		if(usb3[port] && (link == 6 || link == 10 || st & PORT_COLD)) {   // линия зависла на согласовании
			port_reset(port, PORT_WARM_RESET);
			st = mmio_read32(port_reg(port));
		}
		return st & PORT_CONNECTED;
	}

	u8 reset_port(u8 port) override {
		if(!port_reset(port, usb3[port] ? PORT_WARM_RESET : PORT_RESET)) return 0;
		pause_ms(20);
		u32 st = mmio_read32(port_reg(port));
		if((st & (PORT_CONNECTED | PORT_ENABLED)) != (PORT_CONNECTED | PORT_ENABLED)) return 0;
		u8 speed = st >> 10 & 0xF;
		return speed > USB_SUPER ? USB_SUPER : speed;
	}

	bool open(usb_device &dev) override {
		slot_memory &m = slots[dev.id];
		if(!m.context) {   // память под место в таблице берётся один раз
			u8 *p = usb_pages(2);
			if(!p) return false;
			m.context = p;
			m.control.items = (trb*)(p + PAGE);
			m.in.items  = m.control.items + RING_SIZE;
			m.out.items = m.in.items + RING_SIZE;
		}
		dev.address = 0;
		u8 slot = 0;
		if(command(0, T_ENABLE << 10 | (u32)slot_type[dev.root_port] << 16, &slot) != CC_SUCCESS || !slot) return false;
		dev.address = slot;

		memset(m.context, 0, PAGE);
		ring_reset(m.control);
		contexts[slot] = (u32)m.context;

		input_begin(0, 3);
		u32 *s = input_context(0);
		s[0] = dev.route | (u32)dev.speed << 20 | 1 << 27;
		s[1] = (u32)dev.root_port << 16;
		if(dev.tt_hub) s[2] = dev.tt_hub->address | (u32)dev.tt_port << 8;
		input_endpoint(1, 4, dev.mps0, 0, m.control);
		if(command((u32)input, (u32)slot << 24 | T_ADDRESS << 10) != CC_SUCCESS) return false;
		pause_ms(10);
		return true;
	}

	void close(usb_device &dev) override {
		if(!dev.address) return;
		command(0, (u32)dev.address << 24 | T_DISABLE << 10);
		if(!dead) contexts[dev.address] = 0;
	}

	bool update_mps0(usb_device &dev) override {
		input_begin(0, 2);
		input_endpoint(1, 4, dev.mps0, 0, slots[dev.id].control);
		return command((u32)input, (u32)dev.address << 24 | T_EVALUATE << 10) == CC_SUCCESS;
	}

	bool setup_hub(usb_device &dev, u8 ports, u8 think_time) override {
		input_begin(0, 1);
		input_copy_slot(dev);
		u32 *s = input_context(0);
		s[0] |= 1 << 26;
		s[1] = (s[1] & 0xFFFFFF) | (u32)ports << 24;
		if(dev.speed == USB_HIGH) s[2] = (s[2] & ~(3 << 16)) | (u32)think_time << 16;
		return command((u32)input, (u32)dev.address << 24 | T_CONFIGURE << 10) == CC_SUCCESS;
	}

	bool setup_bulk(usb_device &dev) override {
		slot_memory &m = slots[dev.id];
		u32 in = endpoint_index(dev, true), out = endpoint_index(dev, false);
		ring_reset(m.in);
		ring_reset(m.out);
		input_begin(0, 1 | 1u << in | 1u << out);
		input_copy_slot(dev);
		u32 *s = input_context(0);
		s[0] = (s[0] & 0x07FFFFFF) | (in > out ? in : out) << 27;
		input_endpoint(in, 6, dev.in_mps, dev.in_burst, m.in);
		input_endpoint(out, 2, dev.out_mps, dev.out_burst, m.out);
		return command((u32)input, (u32)dev.address << 24 | T_CONFIGURE << 10) == CC_SUCCESS;
	}

	// Убрать точку и добавить заново: только так контроллер сбросит чётность
	// пакетов у точки, которая не останавливалась по ошибке
	bool restart_bulk(usb_device &dev, bool in) override {
		slot_memory &m = slots[dev.id];
		u32 n = endpoint_index(dev, in);
		ring &r = in ? m.in : m.out;
		recover(dev, n, r);
		ring_reset(r);
		input_begin(1u << n, 1 | 1u << n);
		input_copy_slot(dev);
		if(in) input_endpoint(n, 6, dev.in_mps, dev.in_burst, r);
		else   input_endpoint(n, 2, dev.out_mps, dev.out_burst, r);
		return command((u32)input, (u32)dev.address << 24 | T_CONFIGURE << 10) == CC_SUCCESS;
	}

	int control(usb_device &dev, const usb_setup &setup, void *data) override {
		if(dead) return USB_ERROR;
		ring &r = slots[dev.id].control;
		bool in = setup.type & 0x80;
		u32 kind = !setup.length ? 0 : in ? 3 : 2;
		u32 raw[2];
		memcpy(raw, &setup, sizeof(raw));
		ring_put(r, raw[0], raw[1], 8, T_SETUP << 10 | TRB_IMMEDIATE | kind << 16);
		trb *body = nullptr;
		if(setup.length) body = ring_put(r, (u32)data, 0, setup.length, T_DATA << 10 | TRB_SHORT | (in ? TRB_IN : 0));
		trb *last = ring_put(r, 0, 0, 0, T_STATUS << 10 | TRB_REPORT | (in && setup.length ? 0 : TRB_IN));
		return transfer(dev, 1, r, body, last, setup.length, 5000);
	}

	int bulk(usb_device &dev, bool in, void *data, u32 length) override {
		if(dead) return USB_ERROR;
		slot_memory &m = slots[dev.id];
		ring &r = in ? m.in : m.out;
		trb *t = ring_put(r, (u32)data, 0, length, T_NORMAL << 10 | TRB_REPORT | TRB_SHORT);
		return transfer(dev, endpoint_index(dev, in), r, t, t, length, 10000);
	}
};

// Забрать контроллер у BIOS и выключить его SMI
void xhci_host::take_from_bios(u32 cap) {
	mmio_write32(cap, mmio_read32(cap) | 1 << 24);
	if(!wait(cap, 1 << 16, 0, 1000))   // BIOS не отвечает - забираем силой
		mmio_write32(cap, (mmio_read32(cap) & ~(1 << 16)) | 1 << 24);
	u32 ctl = mmio_read32(cap + 4);
	mmio_write32(cap + 4, (ctl & ~0xE011) | 0xE0000000);
}

// Какие порты USB 2, какие USB 3
void xhci_host::read_protocol(u32 cap) {
	u32 range = mmio_read32(cap + 8);
	u32 first = range & 0xFF, count = range >> 8 & 0xFF;
	for(u32 p = first; p < first + count && p <= port_count; p++) {
		if(!p) continue;
		usb3[p] = mmio_read32(cap) >> 24 == 3;
		slot_type[p] = mmio_read32(cap + 12) & 0x1F;
	}
}

bool xhci_host::start(u32 base, const pci_dev &) {
	u32 first = mmio_read32(base);
	if(first == U32_MAX) return false;
	u32 params1 = mmio_read32(base + C_PARAMS1);
	u32 params2 = mmio_read32(base + C_PARAMS2);
	u32 cparams = mmio_read32(base + C_CPARAMS);
	op        = base + (first & 0xFF);
	runtime   = base + (mmio_read32(base + C_RUNTIME) & ~0x1F);
	doorbells = base + (mmio_read32(base + C_DOORBELL) & ~3);
	context_size = cparams & 1 << 2 ? 64 : 32;
	port_count = params1 >> 24;
	if(port_count > MAX_PORTS) port_count = MAX_PORTS;
	dead = false;

	u32 cap = base;
	u32 step = cparams >> 16;
	for(u8 i = 0; step && i < 64; i++) {
		cap += step << 2;
		u32 head = mmio_read32(cap);
		if((head & 0xFF) == 1) take_from_bios(cap);
		if((head & 0xFF) == 2) read_protocol(cap);
		step = head >> 8 & 0xFF;
	}

	// Сбрасывать можно только остановленный контроллер, а трогать - только готовый
	if(!wait(op + O_STATUS, STS_NOT_READY, 0, 1000)) return false;
	mmio_write32(op + O_CMD, mmio_read32(op + O_CMD) & ~(CMD_RUN | 0xC));
	if(!wait(op + O_STATUS, STS_HALTED, STS_HALTED, 100)) return false;
	mmio_write32(op + O_CMD, CMD_RESET);
	pause_ms(2);   // контроллеры Intel виснут, если читать их сразу
	if(!wait(op + O_CMD, CMD_RESET, 0, 10000)) return false;
	if(!wait(op + O_STATUS, STS_NOT_READY, 0, 10000)) return false;
	if(!(mmio_read32(op + O_PAGESIZE) & 1)) return false;   // не умеет страницы по 4 КБ

	// Память, которую контроллер просит для себя. В QEMU он не просит ничего
	u32 scratch = (params2 >> 21 & 0x1F) << 5 | (params2 >> 27);
	u8 *mem = usb_pages(4);
	if(!mem) return false;
	contexts = (u64*)mem;
	input = mem + PAGE;
	events = (trb*)(mem + 2 * PAGE);
	commands.items = (trb*)(mem + 3 * PAGE);
	u32 *segments = (u32*)(mem + 3 * PAGE + RING_SIZE * sizeof(trb));
	if(scratch) {
		u64 *list = (u64*)usb_pages(1 + (scratch * 8 - 1) / PAGE);
		u8 *pages = usb_pages(scratch);
		if(!list || !pages) return false;
		for(u32 i = 0; i < scratch; i++) list[i] = (u32)pages + i * PAGE;
		contexts[0] = (u32)list;
	}

	u32 slot_count = params1 & 0xFF;
	if(slot_count > USB_DEVICES) slot_count = USB_DEVICES;
	mmio_write32(op + O_CONFIG, (mmio_read32(op + O_CONFIG) & ~0xFF) | slot_count);
	mmio_write32(op + O_NOTIFY, 0);
	write64(op + O_CONTEXTS, (u32)contexts);

	ring_reset(commands);
	write64(op + O_CMDRING, ring_position(commands));

	event_index = 0;
	event_cycle = 1;
	segments[0] = (u32)events;
	segments[2] = EVENT_SIZE;
	mmio_write32(runtime + R_IRQ, mmio_read32(runtime + R_IRQ) & ~2);   // работаем опросом
	mmio_write32(runtime + R_SEGCOUNT, 1);
	write64(runtime + R_DEQUEUE, (u32)events);
	write64(runtime + R_SEGTABLE, (u32)segments);   // последним: запись сюда включает кольцо событий

	mmio_write32(op + O_CMD, CMD_RUN);
	if(!wait(op + O_STATUS, STS_HALTED, 0, 100)) return false;
	if(cparams & 1 << 3) for(u8 p = 1; p <= port_count; p++) port_write(p, PORT_POWER);
	return true;
}

// На чипсетах Intel одни и те же разъёмы переключаются между EHCI и xHCI
static void intel_ports_to_xhci(const pci_dev &dev) {
	static bool has_ehci;
	has_ehci = false;
	if((pci_read(dev.bus, dev.slot, dev.func, 0) & 0xFFFF) != 0x8086) return;
	pci_each(0x0C03, [](const pci_dev &d) {
		if(d.prog_if == 0x20 && (pci_read(d.bus, d.slot, d.func, 0) & 0xFFFF) == 0x8086) has_ehci = true;
	});
	if(!has_ehci) return;
	pci_write(dev.bus, dev.slot, dev.func, 0xD8, pci_read(dev.bus, dev.slot, dev.func, 0xDC));   // USB 3
	pci_write(dev.bus, dev.slot, dev.func, 0xD0, pci_read(dev.bus, dev.slot, dev.func, 0xD4));   // USB 2
}

void xhci_ports_back(const pci_dev &dev) {
	if((pci_read(dev.bus, dev.slot, dev.func, 0) & 0xFFFF) != 0x8086) return;
	pci_write(dev.bus, dev.slot, dev.func, 0xD8, 0);
	pci_write(dev.bus, dev.slot, dev.func, 0xD0, 0);
}

usb_host *xhci_start(const pci_dev &dev) {
	static xhci_host hosts[MAX_HOSTS];
	static u8 used = 0;
	u32 base = pci_memory(dev);
	if(used == MAX_HOSTS || !base || !hosts[used].start(base, dev)) return nullptr;
	intel_ports_to_xhci(dev);
	return &hosts[used++];
}
