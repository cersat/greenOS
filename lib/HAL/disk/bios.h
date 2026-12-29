#ifndef BIOS_H
#define BIOS_H

#include "../hal-disk.h"

extern const disk_driver bios_driver;   // INT13h через трамплин, только загрузочный диск

#endif
