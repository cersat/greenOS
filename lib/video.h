#ifndef VIDEO_H
#define VIDEO_H

#include "in-out.h"
#include "string.h"
#include "command.h"

#define VGA_WIDTH 80
#define VGA_HEIGHT 25
#define VGA_SIZE 4000

enum {
  space = ' ',
  newline = '\n',
};

extern u8 automs;
extern u8 VGA_COLOR;

void ser_putc(char c);

void move_cursor(void);
void del_symbol(void);

void set_char(u8 x, u8 y, char c);
void set_color(u8 x, u8 y, char c);
char get_char(u8 x, u8 y);
char get_color(u8 x, u8 y);

void clear_screen(void);
void move_screen(void);

void print_dec(u32 value);
void print_bin(u32 value);
void print_bit(u32 value, u8 bits);
void print_hex(u32 value);

void write_string(const char*);
void write_string_point(const char* s, int *x, int y);

void put_char_color(char c, int color);
void put_char(char c);

// s - строка, d - число, x - число в HEX, b - число в битах, c - символ
void wsf_point(int x, int y, const char *fmt, ...);

// s - строка, d - число, x - число в HEX, b - число в битах, c - символ
void wsf(const char *fmt, ...);

void init_terminals(void); 

class terminal {
	private:
	u8 FAKEVGA[VGA_SIZE];
	void set_cell(u16 pos, char c, u8 color);

	public:
	u8 number; // public чтобы можно было задать
	u16 ccursor = 0;
	u16 aautoms = 0;
	u8 VVGA_COLOR = 0x2;
	char num[CMD_BUFFER_SIZE];
	char path[128] = "/";
	u8 count = 0;

	void move_cursor();
	void del_symbol(void);
	void clear_screen(void);
	void set_char(u8 x, u8 y, char c);
	void set_color(u8 x, u8 y, char c);
	char get_char(u8 x, u8 y);
	char get_color(u8 x, u8 y);
	void move_screen();
	void copy_screen(char *buf);
	void draw_screen();
	void paste_screen(volatile char *buf);
	void put_char_color(char c, int color);
	void put_char(char c);
	void print_dec(u32 value);
	void print_hex(u32 value);
	void print_bin(u32 value);
	void print_bit(u32 value, u8 bits);
	void write_string(const char* s);
	void write_string_point(const char* s, int *x, int y);
	void vwsf_point(int x, int y, const char *fmt, va_list args);
	void wsf_point(int x, int y, const char *fmt, ...);
	void vwsf(const char *fmt, va_list args);
	void wsf(const char *fmt, ...);
};

extern u8 termin;
extern terminal terminals[10];

#endif