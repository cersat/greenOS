#include "bioscall.h"
#include "tramp_blob.h"
#include "../../string.h"

// Адреса, о которых договорились с tramp.asm
#define TRAMP  ((void*)0x2000)
#define REGS   ((void*)0x5030)
#define NUMBER (*(volatile u8*)0x5042)
#define CARRY  (*(volatile u8*)0x5043)

extern "C" void bios_call(void);

bool bios_int(u8 number, bios_regs &r) {
	memcpy(TRAMP, tramp_bin, tramp_bin_len);
	memcpy(REGS, &r, sizeof(r));
	NUMBER = number;
	bios_call();
	memcpy(&r, REGS, sizeof(r));
	return CARRY;
}
