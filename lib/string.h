#ifndef STRING_H
#define STRING_H

#include "in-out.h"

typedef __builtin_va_list va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, type)   __builtin_va_arg(ap, type)
#define va_end(ap)         __builtin_va_end(ap)

// str - исходные строки
// buffer - пустой массив с достаточным размером
char *strcat(char *buffer, const char *str1);

// buf - массив для результата, value - число
char *bin_to_str(char *buf, u32 value);

// buf - массив для результата, value - число, bits - количество выводимых битов
char *bit_to_str(char *buf, u32 value, u8 bits);

// n - число, buf - массив для результата, size - размер буфера
// Функция пишет строку вида "0A", "FF" и т.д.
char *hex_to_str(u8 n, char* buf, int size);

// n - число, buf - массив символов, size - размер массива
char *int_to_str(int n, char* buf, int size);

// Преобразует строку вида "1234" в число 1234
int str_to_int(const char* str);

// Преобразует символ 0123456789abcdef в число
u8 str_to_hex(char c);

// Эти функции компилятор вставляет в код сам (инициализация массивов нулями,
// копирование структур), поэтому им нужны имена без C++-манглинга
extern "C" {
void *memset(volatile void *dest, int val, unsigned int n);
void *memcpy(volatile void *dest, volatile const void *src, unsigned int n);
int memcmp(const void *a, const void *b, unsigned int n);
}

int strcmp(const char* s1, const char* s2);
char *cut(char *str, const char *needle);
u32 strlen(const char *s);
char *stradd(char *buffer, const char *str, const char *str2);

char *sf(char *out, u32 size, const char *fmt, ...);

#endif