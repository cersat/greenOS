#ifndef COMMAND_H
#define COMMAND_H

#include "in-out.h"

#define CMD_BUFFER_SIZE 256
extern char num[CMD_BUFFER_SIZE];
extern int count;

#define RET_ERRCODE(code, str) \
    do { \
        ret.errorcode = (code); \
        strcat(ret.error, str); \
        return ret; \
    } while(0)

#define COMMAND(name) {cmd_##name, #name}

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

typedef struct {
    cmd_ret (*func_ptr)(cmd_args, u8, u8**, u16*, u32*);
    const char name[32];
} asm_cmd;

char *parse_vars(char *str, char **var_names, char **var_values, u32 var_count);
cmd_args get_args(char *str_args);
char *get_arg_p(cmd_args *args, u8 num);
u32 get_address(u8 **memory, u16 size, char *temp);
#define get_arg(a, n) get_arg_p(&(a), (n))

#endif
