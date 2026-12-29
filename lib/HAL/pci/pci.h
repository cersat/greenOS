#ifndef PCI_H
#define PCI_H

#include "../../in-out.h"

struct pci_dev {
	u16 bus;
	u8  slot, func, prog_if;
};

// Вызывает found для каждого PCI-устройства класса cls (класс << 8 | подкласс)
void pci_each(u16 cls, void (*found)(const pci_dev &dev));

// Адрес регистров устройства из BAR0. 0 = не достать
u32 pci_memory(const pci_dev &dev);

// Усыпить устройство (D3), если оно умеет
void pci_sleep(const pci_dev &dev);

#endif
