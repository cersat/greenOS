#include "framebuffer.h"
#include "glyphs.h"
#include "../pci/pci.h"
#include "../hal-boot.h"

static u32 palette[16] = {
	0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
	0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

static u32 address, pitch;   // начало экрана и байт в строке

static void framebuffer_paint(u8 x, u8 y, const u8 *rows, u8 color) {
	u32 ink = palette[color & 0xF], paper = palette[color >> 4];
	u32 line = address + y * FONT_H * pitch + x * FONT_W * 4;
	for(u8 i = 0; i < FONT_H; i++, line += pitch)
		for(u8 j = 0; j < FONT_W; j++) mmio_write32(line + j * 4, rows[i] & (0x80 >> j) ? ink : paper);
}

static u16 bochs(u16 index) {
	outw(0x1CE, index);
	return inw(0x1CF);
}

static void bochs(u16 index, u16 value) {
	outw(0x1CE, index);
	outw(0x1CF, value);
}

// UEFI уже включил графику, рисуем посередине
static bool uefi_start(void) {
	u32 width = BOOT->width, height = BOOT->height;
	if(!boot_uefi() || width < TEXT_W || height < TEXT_H) return false;
	pitch = BOOT->pitch;
	u32 screen = reach(BOOT->screen, BOOT->screen_high, pitch * height);
	if(!screen) return false;
	for(u32 y = 0; y < height; y++)
		for(u32 x = 0; x < width; x++) mmio_write32(screen + y * pitch + x * 4, 0);
	address = screen + (height - TEXT_H) / 2 * pitch + (width - TEXT_W) / 2 * 4;
	if(BOOT->rgb) for(u32 &c : palette) c = c >> 16 | (c & 0xFF00) | (c & 0xFF) << 16;
	return true;
}

static bool bochs_start(void) {
	u16 id = bochs(0);
	if(id < 0xB0C2 || id > 0xB0CF) return false;
	address = 0xE0000000;   // если карта не на PCI
	pci_each(0x0300, [](const pci_dev &d) {
		u32 bar = pci_read(d.bus, d.slot, d.func, 0x10);
		if(bar & 1) bar = pci_read(d.bus, d.slot, d.func, 0x14);   // первыми бывают порты
		address = bar & ~0xF;
	});
	bochs(4, 0);
	bochs(1, TEXT_W);
	bochs(2, TEXT_H);
	bochs(3, 32);
	bochs(4, 0x41);         // включить, память видна целиком
	if(bochs(1) != TEXT_W || bochs(2) != TEXT_H || bochs(3) != 32) {
		bochs(4, 0);
		return false;
	}
	pitch = bochs(6) * 4;
	return true;
}

static bool framebuffer_probe(void) {
	if(!uefi_start() && !bochs_start()) return false;
	glyphs_start(framebuffer_paint);
	return true;
}

const video_driver framebuffer_driver = {framebuffer_probe, glyphs_set_ch, glyphs_get_ch,
	glyphs_set_cl, glyphs_get_cl, glyphs_set_cur};
