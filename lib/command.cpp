#include "command.h"
#include "video.h"
#include "keyboard.h"
#include "string.h"

static char parsed_vars_buf[CMD_BUFFER_SIZE];

char *parse_vars(char *str, char **var_names, char **var_values, u32 var_count) {
    u8 in_var = 0;
    u8 in_esc = 0;
    char var_symbol = '%';
    char esc_symbol = '^';
    char var[CMD_BUFFER_SIZE / 4];
    int final_ptr = 0;
    int var_ptr = 0;

    while (*str) {
        char c = *str;
        str++;

        if (in_var) {
            if (c == var_symbol) {
                in_var = 0;
                var[var_ptr] = '\0';

                u8 found = 0;
                for (u32 i = 0; i < var_count; i++) {
                    if (strcmp(var, var_names[i]) == 0) {
                        int vlen = strlen(var_values[i]);
                        if (final_ptr + vlen < CMD_BUFFER_SIZE) {
                            memcpy(&parsed_vars_buf[final_ptr], var_values[i], vlen);
                            final_ptr += vlen;
                        }
                        found = 1;
                        break;
                    }
                }
                // переменная не найдена - вставляем как есть (%name%), чтобы не терять данные молча
                if (!found) {
                    if (final_ptr < CMD_BUFFER_SIZE - 1) {
                        parsed_vars_buf[final_ptr++] = var_symbol;
                    }
                    if (final_ptr + var_ptr < CMD_BUFFER_SIZE) {
                        memcpy(&parsed_vars_buf[final_ptr], var, var_ptr);
                        final_ptr += var_ptr;
                    }
                    if (final_ptr < CMD_BUFFER_SIZE - 1) {
                        parsed_vars_buf[final_ptr++] = var_symbol;
                    }
                }
                var_ptr = 0;
            } else {
                if (var_ptr < (int)(CMD_BUFFER_SIZE / 4) - 1) {
                    var[var_ptr] = c;
                    var_ptr++;
                }
            }
            continue;
        }

        if (in_esc) {
            if (final_ptr < CMD_BUFFER_SIZE - 1) {
                parsed_vars_buf[final_ptr] = c;
                final_ptr++;
            }
            in_esc = 0;
            continue;
        }

        if (c == esc_symbol) {
            in_esc = 1;
            continue;
        }

        if (c == var_symbol) {
            in_var = 1;
            continue;
        }

        if (final_ptr < CMD_BUFFER_SIZE - 1) {
            parsed_vars_buf[final_ptr] = c;
            final_ptr++;
        }
    }

    parsed_vars_buf[final_ptr] = '\0';
    return parsed_vars_buf;
}

cmd_args get_args(char *str_args) {
    u8 in_quotes = 0;
    int amount_args = 0;

    if (str_args[0] == '\0') {
        cmd_args empty_args = {};
        empty_args.amount = 0;
        return empty_args;
    } else amount_args++;
    
    // Запоминаем, где начинается первый аргумент
    cmd_args argss;
    memset(argss.args, 0, CMD_BUFFER_SIZE);
    //argss.args = *str_args;

    for (int i = 0, j = 0; str_args[i]; i++) {
        if (str_args[i] == '"') {
            in_quotes = !in_quotes;
            continue;
        }
        
        if (j >= CMD_BUFFER_SIZE - 1) break;
        if (str_args[i] == ' ' && !in_quotes) {
            argss.args[j++] = 0; // Превращаем пробел в конец строки
            amount_args++;
            continue;
        }
        argss.args[j++] = str_args[i];
    }

    argss.amount = amount_args;
    return argss; // Возвращаем заполненную структуру
}

// Принимает УКАЗАТЕЛЬ на cmd_args: возвращаемая строка лежит внутри самой
// структуры вызывающего, а не в её копии (иначе указатель повисает и
// затирается следующим же вызовом функции). Снаружи используй макрос get_arg.
char *get_arg_p(cmd_args *args, u8 num) {
    u8 achnum = 0;
    char *argptr = args->args;
    while(achnum < num) {
        if(*argptr == 0) achnum++;
        if(achnum > args->amount) return 0;
        argptr++;
    }
    return argptr;
}

// Числовой аргумент:
// N - число по адресу N
// >N - Число по адресу по адресу N
// *N - двухбайтовое число в ячейках N,N+1 (как адрес: достаёт до любой ячейки)
// =N - число N
// В байткоде это байт: старшие 2 бита - вид, младшие 6 - само N. Если N больше 60, там
// 61, 62 или 63, а N лежит следом в 1, 2 или 4 байтах
enum { NUM_CELL, NUM_PTR, NUM_WORD, NUM_CONST };

// Записывает аргумент в code, возвращает, сколько байт занял
u32 put_num(u8 *code, char *text) {
	u8 kind = text[0] == '=' ? NUM_CONST : text[0] == '*' ? NUM_WORD : text[0] == '>' ? NUM_PTR : NUM_CELL;
	int n = str_to_int(&text[kind != NUM_CELL]);
	if(n < 0 && kind != NUM_CONST) kind = NUM_CONST, n = 0;   // такой ячейки нет, читается ноль
	u32 value = n;
	u8 log = value <= 0xFF ? 0 : value <= 0xFFFF ? 1 : 2;
	if(value <= 60) {
		code[0] = kind << 6 | value;
		return 1;
	}
	code[0] = kind << 6 | (61 + log);
	memcpy(&code[1], &value, 1 << log);
	return 1 + (1 << log);
}

// Читает аргумент с места *ip и сдвигает его дальше
u32 get_num(u8 *code, u32 *ip, u8 *memory, u16 size) {
	u8 kind = code[*ip] >> 6;
	u32 a = code[(*ip)++] & 63;
	if(a > 60) {
		u8 bytes = 1 << (a - 61);
		a = 0;
		memcpy(&a, &code[*ip], bytes);
		*ip += bytes;
	}
	if(kind == NUM_CONST) return a;
	if(!memory || a >= size) return 0;
	if(kind == NUM_CELL) return memory[a];
	if(a + 1 >= size) return 0;
	u32 p = memory[a] | memory[a + 1] << 8;
	if(kind == NUM_WORD) return p;
	return p < size ? memory[p] : 0;
}
