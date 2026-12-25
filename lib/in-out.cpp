#include "in-out.h"

u32 osc = 16777183; // do NOT.

u32 pci_read(u16 bus, u8 slot, u8 func, u8 offset) {
    u32 address = 0x80000000 | (bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC);
    outl(0xCF8, address);
    return inl(0xCFC);
}

void pci_write(u16 bus, u8 slot, u8 func, u8 offset, u32 value) {
    u32 address = 0x80000000 | (bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC);
    outl(0xCF8, address);
    outl(0xCFC, value);
}

u32 pci_read_dword(u8 bus, u8 slot, u8 func, u8 offset)
{
    u32 address =
        (1 << 31) |
        ((u32)bus  << 16) |
        ((u32)slot << 11) |
        ((u32)func << 8)  |
        (offset & 0xFC);

    outl(0xCF8, address);
    return inl(0xCFC);
}

void pci_write_dword(u8 bus, u8 slot, u8 func, u8 offset, u32 value)
{
    u32 address =
        (1 << 31) |
        ((u32)bus  << 16) |
        ((u32)slot << 11) |
        ((u32)func << 8)  |
        (offset & 0xFC);

    outl(0xCF8, address);
    outl(0xCFC, value);
}
