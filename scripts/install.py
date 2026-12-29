#!/usr/bin/env python3
# Ставит greenOS на образ диска или флешку: boot.asm в первый сектор, ядро за ним,
# загрузчик UEFI в FAT-раздел в конце. Если на диске нет MAT, форматирует, потом
# кладёт в MAT сумму ядра и всё из insertfs/. Остальные файлы не трогает.
#   install.py ДИСК os-image.bin BOOTX64.EFI [format]
# format - согласие стереть файлы greenOS, если под раздел приходится отрезать место.
# Когда раздел уже есть, это слово ничего не делает

import os
import stat
import subprocess
import sys
import tempfile

SECTOR = 512
MAT = 299                 # заголовок, за ним список файлов и карта занятости, как в lib/fs.cpp
BITMAP = 301
ESP_SECTORS = 40 * 2048   # FAT32 меньше 33 МБ не бывает
ESP_TYPE = 0xEF
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KERNEL_SUM = "/krnl/checksum"   # с этим ядро сверяет себя при загрузке


def die(msg):
	sys.exit("install.py: " + msg)


def find_esp(mbr):
	for i in range(446, 510, 16):
		size = int.from_bytes(mbr[i + 12:i + 16], "little")
		if mbr[i + 4] == ESP_TYPE and size == ESP_SECTORS:   # чужой раздел не подойдёт
			return int.from_bytes(mbr[i + 8:i + 12], "little")
	return 0


def tool(*args):
	try:
		subprocess.run(args, check=True)
	except FileNotFoundError:
		die("нет " + args[0] + ", поставь: sudo apt install mtools")
	except subprocess.CalledProcessError:
		die(args[0] + " не сработал")


# FAT собираем в файле: писать прямо на флешку mtools умеет не всегда.
# Нули в конце не нужны, это пустое место
def make_fat(efi, start):
	with tempfile.NamedTemporaryFile() as tmp:
		tmp.truncate(ESP_SECTORS * SECTOR)
		tool("mformat", "-i", tmp.name, "-F", "-T", str(ESP_SECTORS), "-h", "255", "-s", "63", "-H", str(start), "::")
		tool("mmd", "-i", tmp.name, "::/EFI", "::/EFI/BOOT")
		tool("mcopy", "-i", tmp.name, efi, "::/EFI/BOOT/BOOTX64.EFI")
		with open(tmp.name, "rb") as f:
			fat = f.read().rstrip(b"\0")
	return fat + bytes(-len(fat) % SECTOR)


# То же, что format() в lib/fs.cpp. end - где кончается место greenOS
def format_mat(f, end):
	f.seek(MAT * SECTOR)
	f.write((b"MAT" + b"greenOS".ljust(16, b"\0") + BITMAP.to_bytes(4, "little")).ljust(SECTOR, b"\0"))
	f.write(bytes((1 + (end - BITMAP + 4095) // 4096) * SECTOR))


def add_file(disk, src, dst):
	tool(sys.executable, os.path.join(ROOT, "scripts", "matadd.py"), "-r", "file", disk, src, dst)


def fill_mat(disk, kernel):
	with tempfile.NamedTemporaryFile("w") as tmp:
		tmp.write(str(sum(kernel) % 512))
		tmp.flush()
		add_file(disk, tmp.name, KERNEL_SUM)
	files = os.path.join(ROOT, "insertfs")
	for path, dirs, names in os.walk(files):
		dirs.sort()
		for name in sorted(names):
			src = os.path.join(path, name)
			add_file(disk, src, "/" + os.path.relpath(src, files))


def main():
	if len(sys.argv) not in (4, 5) or sys.argv[4:] not in ([], ["format"]):
		die("нужно: ДИСК os-image.bin BOOTX64.EFI [format] (флешка должна быть воткнута одна)")
	disk, image, efi = sys.argv[1:4]
	with open(image, "rb") as f:
		os_image = f.read()
	if not 1 < len(os_image) / SECTOR <= MAT:
		die(image + " не похож на образ greenOS")
	# до самого MAT: хвост прошлого ядра испортил бы сумму
	os_image = os_image.ljust(MAT * SECTOR, b"\0")

	is_file = stat.S_ISREG(os.stat(disk).st_mode)
	try:
		# O_EXCL не даст писать на примонтированную флешку
		fd = os.open(disk, os.O_RDWR | (0 if is_file else os.O_EXCL))
	except OSError as e:
		die("не открыть " + disk + ": " + e.strerror)
	with open(fd, "r+b") as f:
		total = f.seek(0, os.SEEK_END) // SECTOR
		f.seek(0)
		mbr = bytearray(f.read(SECTOR))
		f.seek(MAT * SECTOR)
		has_mat = f.read(3) == b"MAT"

		start = find_esp(mbr)
		cut = False
		if not start and is_file:       # файл просто растёт, место greenOS не меняется
			start = total
		elif not start:
			start = (total - ESP_SECTORS) // 2048 * 2048
			cut = has_mat
			if start < 2 * ESP_SECTORS:
				die("диск слишком мал")
			if cut and len(sys.argv) != 5:
				die("под раздел UEFI надо отрезать место, файлы greenOS на диске пропадут. "
					"Если согласен, добавь в конец команды слово format")
		fat = make_fat(efi, start)          # всё, что может не получиться, - до первой записи

		if is_file:
			f.truncate(max(total, start + ESP_SECTORS) * SECTOR)
		if cut or not has_mat:
			format_mat(f, start)
		if not find_esp(mbr):
			mbr[446:510] = b"\x00\xFE\xFF\xFF\xEF\xFE\xFF\xFF" + \
				start.to_bytes(4, "little") + ESP_SECTORS.to_bytes(4, "little") + bytes(48)
		mbr[:446] = os_image[:446]
		mbr[510:512] = b"\x55\xAA"
		f.seek(start * SECTOR)
		f.write(fat)
		f.seek(0)
		f.write(mbr + os_image[SECTOR:])
		f.flush()
		os.fsync(f.fileno())
		fill_mat(disk, os_image[SECTOR:])
	print("greenOS записана на " + disk)


main()
