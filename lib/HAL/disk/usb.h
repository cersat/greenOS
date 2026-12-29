#ifndef USB_H
#define USB_H

#include "../hal-disk.h"
#include "common.h"

extern const disk_driver usb_driver;   // флешки на xHCI (USB 3) и EHCI (USB 2), в том числе за хабами

// Скорости с номерами из xHCI
#define USB_FULL  1
#define USB_LOW   2
#define USB_HIGH  3
#define USB_SUPER 4

// Результат обмена: сколько байт передано или один из этих кодов
#define USB_STALL (-1)   // устройство отказалось выполнять
#define USB_ERROR (-2)   // обмен не состоялся

#define USB_DEVICES 16   // вместе с хабами
#define PAGE        4096

struct usb_setup {
	u8  type, request;
	u16 value, index, length;
} __attribute__((packed));

class usb_host;

struct usb_device {
	usb_host *host;       // nullptr = место свободно
	u8  id;               // место в таблице устройств
	u8  root_port;        // порт контроллера, с которого начинается путь к устройству
	u8  depth;            // сколько хабов по дороге
	u32 route;            // порты этих хабов по 4 бита
	u8  speed;
	u8  address;          // адрес на шине (в xHCI - номер слота)
	usb_device *tt_hub;   // хаб USB 2, который переводит скорость для медленного устройства
	u8  tt_port;
	u16 mps0;             // размер пакета управляющей точки

	u8  interface;
	u8  in, out;          // номера точек bulk
	u16 in_mps, out_mps;
	u8  in_burst, out_burst;
};

// Контроллер. Буферы ему передают только из статической памяти ядра:
// он пишет в них сам, а адреса там физические
class usb_host {
public:
	virtual void stop(void) = 0;                           // остановить насовсем
	virtual u8   ports(void) = 0;
	virtual bool connected(u8 port) = 0;
	virtual u8   reset_port(u8 port) = 0;                  // скорость устройства, 0 = не вышло
	virtual bool open(usb_device &dev) = 0;                // выдать устройству адрес
	virtual void close(usb_device &dev) = 0;
	virtual bool update_mps0(usb_device &dev) = 0;
	virtual bool setup_hub(usb_device &dev, u8 ports, u8 think_time) = 0;
	virtual bool setup_bulk(usb_device &dev) = 0;
	virtual int  control(usb_device &dev, const usb_setup &setup, void *data) = 0;
	virtual int  bulk(usb_device &dev, bool in, void *data, u32 length) = 0;
	virtual bool restart_bulk(usb_device &dev, bool in) = 0;   // начать точку с чистого листа
};

// Включают контроллер, nullptr = не вышло
usb_host *xhci_start(const pci_dev &dev);
usb_host *ehci_start(const pci_dev &dev);
// Вернуть разъёмы от xHCI обратно к EHCI
void xhci_ports_back(const pci_dev &dev);

// Обнулённые страницы на всё время работы ОС, nullptr = кончились
u8 *usb_pages(u32 count);

#endif
