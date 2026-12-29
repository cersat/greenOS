#ifndef AHCI_H
#define AHCI_H

#include "../hal-disk.h"

extern const disk_driver ahci_driver;   // SATA, одна команда за раз через DMA

#endif
