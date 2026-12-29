#ifndef COMMAND_H
#define COMMAND_H

#include "in-out.h"

#define CMD_BUFFER_SIZE 256
extern char num[CMD_BUFFER_SIZE];
extern int count;

#define RET_ERRCODE(code, str) \
    do { \
        ret.errorcode = (code); \
        ret.error[0] = '\0'; \
        strcat(ret.error, str); \
        return ret; \
    } while(0)

#define COMMAND(name) {cmd_##name, #name}
#define ASMCMD(name, format) {cmd_##name, #name, format}

typedef struct {
    int errorcode = 0;
    char error[64];
} cmd_ret;

typedef struct {
    char args[CMD_BUFFER_SIZE];
    u8 amount;
} cmd_args;

typedef struct {
    cmd_ret (*func_ptr)(cmd_args, u8);
    const char name[32];
} run_cmd;

// Готовые аргументы инструкции: числа по порядку и строка
typedef struct {
	u32 num[3];
	char *str;
} asm_args;

typedef struct {
    cmd_ret (*func_ptr)(asm_args, u8, u8**, u16*, u32*);
    const char name[32];
    const char *format;   // по букве на аргумент: n - число, s - строка, j - куда прыгнуть
} asm_cmd;

char *parse_vars(char *str, char **var_names, char **var_values, u32 var_count);
cmd_args get_args(char *str_args);
char *get_arg_p(cmd_args *args, u8 num);
u32 put_num(u8 *code, char *text);
u32 get_num(u8 *code, u32 *ip, u8 *memory, u16 size);
#define get_arg(a, n) get_arg_p(&(a), (n))

#endif
