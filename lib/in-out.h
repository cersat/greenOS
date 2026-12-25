#ifndef IN_OUT_H
#define IN_OUT_H

typedef unsigned char       u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;

typedef   signed char       s8;
typedef   signed short     s16;
typedef   signed int       s32;
typedef   signed long long s64;

#define  U8_MAX 255U
#define U16_MAX 65535U
#define U32_MAX 4294967295U
#define U64_MAX 18446744073709551615ULL

#define  S8_MAX 127
#define S16_MAX 32767
#define S32_MAX 2147483647
#define S64_MAX 9223372036854775807LL

extern u32 osc;

// Определены прямо в заголовке: always_inline работает, только когда тело
// видно в том же файле, где происходит вызов.
__attribute__((always_inline)) static inline void outb(u16 port, u8 value) {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

__attribute__((always_inline)) static inline u8 inb(u16 port) {
    u8 value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

__attribute__((always_inline)) static inline void outw(u16 port, u16 val) {
   asm volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

__attribute__((always_inline)) static inline u16 inw(u16 port) {
    u16 ret;
   asm volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

__attribute__((always_inline)) static inline void outl(u16 port, u32 value) {
    asm volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

__attribute__((always_inline)) static inline u32 inl(u16 port) {
    u32 value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

u32 pci_read(u16 bus, u8 slot, u8 func, u8 offset);
void pci_write(u16 bus, u8 slot, u8 func, u8 offset, u32 value);
u32 pci_read_dword(u8 bus, u8 slot, u8 func, u8 offset);
void pci_write_dword(u8 bus, u8 slot, u8 func, u8 offset, u32 val);

__attribute__((always_inline)) static inline u32 mmio_read32(u32 addr) {
    return *(volatile u32*)addr;
}

__attribute__((always_inline)) static inline void mmio_write32(u32 addr, u32 val) {
    *(volatile u32*)addr = val;
}

__attribute__((always_inline)) static inline void sti(void) {
    asm volatile("sti");
}

__attribute__((always_inline)) static inline void cli(void) {
    asm volatile("cli");
}

#endif