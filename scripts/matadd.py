#!/usr/bin/env python3
# matadd.py - добавляет файл в MAT (greenOS) на виртуальном диске или на физическом.
#
#   matadd.py [-r] <режим> <место> <файл> <имя_в_MAT>
#
#   -r         если файл с таким именем уже есть - заменить его (по умолчанию ошибка)
#   режим      file - место это путь к образу диска
#              disk - место это устройство: sdb, sdb1 или /dev/sdb
#   место      путь к образу или имя устройства
#   файл       что записать (путь на этом компьютере)
#   имя_в_MAT  как файл будет называться внутри MAT, например /hello.txt
#
# Формат взят из lib/fs.cpp: марка файла (path[128], first, part_count),
# части по 512 байт (508 данных + 4 байта LBA следующей части), список
# файлов цепочкой секторов (127 марок + next), bitmap свободных секторов.

import os
import sys

SECTOR = 512
PART_SIZE = 508
SLOTS = 127
DISK_S = 299
LIST_S = 300
MAX_NAME = 127


def die(msg):
	print("matadd: " + msg, file=sys.stderr)
	sys.exit(1)


def u32(buf, off):
	return int.from_bytes(buf[off:off + 4], "little")


def put32(buf, off, val):
	buf[off:off + 4] = val.to_bytes(4, "little")


class Disk:
	def __init__(self, path):
		try:
			self.f = open(path, "r+b", buffering=0)
		except PermissionError:
			die("нет прав на " + path + " (для устройства нужен sudo)")
		except OSError as e:
			die("не открыть " + path + ": " + str(e))
		self.f.seek(0, os.SEEK_END)
		self.total = self.f.tell() // SECTOR
		self.f.seek(0)
		mbr = self.f.read(SECTOR)
		for i in range(446, 510, 16):   # раздел UEFI (тип 0xEF) не наш, как и в hal-disk.cpp
			if mbr[i + 4] == 0xEF:
				self.total = min(self.total, u32(mbr, i + 8))
		self.cache = {}   # lba -> bytearray, прочитанные сектора
		self.dirty = {}   # lba -> bytearray, то что запишем в конце

	def read(self, lba):
		if lba in self.dirty:
			return bytearray(self.dirty[lba])
		if lba in self.cache:
			return bytearray(self.cache[lba])
		if lba >= self.total:
			die("сектор %d за пределами диска" % lba)
		self.f.seek(lba * SECTOR)
		data = self.f.read(SECTOR)
		if len(data) != SECTOR:
			die("не прочитать сектор %d" % lba)
		self.cache[lba] = bytearray(data)
		return bytearray(data)

	def write(self, lba, data):
		assert len(data) == SECTOR
		self.dirty[lba] = bytearray(data)

	def flush(self, order):
		# order - список lba в том порядке, в каком их нужно записать
		for lba in order:
			self.f.seek(lba * SECTOR)
			self.f.write(bytes(self.dirty[lba]))
		os.fsync(self.f.fileno())
		self.f.close()


class Mat:
	def __init__(self, disk):
		self.d = disk
		hdr = disk.read(DISK_S)
		if hdr[0:3] != b"MAT":
			die("на секторе %d нет сигнатуры MAT: диск не отформатирован" % DISK_S)
		self.label = bytes(hdr[3:19]).split(b"\0")[0].decode("utf-8", "replace")
		self.diskptr = u32(hdr, 19)
		total = disk.total
		if total < LIST_S + 100:
			die("диск слишком мал для MAT")
		if total <= self.diskptr:
			die("повреждён заголовок: указатель bitmap за диском")
		span = total - self.diskptr
		self.bitmap_sectors = max(1, (span + 4095) // 4096)
		self.data_start = self.diskptr + self.bitmap_sectors
		self.data_total = total - self.data_start if total > self.data_start else 0
		self.order_data = []   # порядок записи: сначала данные
		self.order_mark = []
		self.order_bitmap = []
		self.order_list = []

	def alloc(self):
		for sec in range(self.bitmap_sectors):
			bm = self.d.read(self.diskptr + sec)
			for local in range(4096):
				gidx = sec * 4096 + local
				if gidx >= self.data_total:
					break
				if not (bm[local // 8] >> (local % 8)) & 1:
					bm[local // 8] |= 1 << (local % 8)
					lba = self.diskptr + sec
					self.d.write(lba, bm)
					if lba not in self.order_bitmap:
						self.order_bitmap.append(lba)
					return self.data_start + gidx
		die("на диске нет свободного места")

	def find(self, path):
		cur = LIST_S
		while cur:
			buf = self.d.read(cur)
			for i in range(SLOTS):
				mark = u32(buf, i * 4)
				if mark == 0:
					continue
				m = self.d.read(mark)
				if bytes(m[0:128]).split(b"\0")[0] == path:
					return mark
			cur = u32(buf, 508)
		return 0

	def free_slot(self):
		# возвращает (lba сектора списка, номер слота); при необходимости
		# достраивает цепочку списка новым сектором
		cur = LIST_S
		while True:
			buf = self.d.read(cur)
			for i in range(SLOTS):
				if u32(buf, i * 4) == 0:
					return cur, i
			nxt = u32(buf, 508)
			if nxt == 0:
				new = self.alloc()
				self.d.write(new, bytearray(SECTOR))
				self.order_data.append(new)
				put32(buf, 508, new)
				self.d.write(cur, buf)
				if cur not in self.order_list:
					self.order_list.append(cur)
				return new, 0
			cur = nxt

	def free(self, lba):
		gidx = lba - self.data_start
		sec = gidx // 4096
		local = gidx % 4096
		bm = self.d.read(self.diskptr + sec)
		bm[local // 8] &= ~(1 << (local % 8)) & 0xFF
		self.d.write(self.diskptr + sec, bm)
		if self.diskptr + sec not in self.order_bitmap:
			self.order_bitmap.append(self.diskptr + sec)

	def remove(self, mark):
		# то же, что deleteFile в lib/fs.cpp: цепочка частей, марка, слот в списке.
		# Освобождённые сектора сразу идут в оборот, поэтому обрыв посреди записи
		# может испортить заменяемый файл (для остальных файлов безопасно).
		seen = set()
		cur = u32(self.d.read(mark), 128)
		while cur and cur not in seen:
			seen.add(cur)
			nxt = u32(self.d.read(cur), 508)
			self.free(cur)
			cur = nxt
		self.free(mark)

		cur = LIST_S
		while cur:
			buf = self.d.read(cur)
			for i in range(SLOTS):
				if u32(buf, i * 4) == mark:
					put32(buf, i * 4, 0)
					self.d.write(cur, buf)
					if cur not in self.order_list:
						self.order_list.append(cur)
					return
			cur = u32(buf, 508)

	def add(self, path, content, replace=False):
		old = self.find(path)
		if old:
			if not replace:
				die("файл %s уже есть в MAT" % path.decode("utf-8", "replace"))
			self.remove(old)

		mark = self.alloc()
		parts = (len(content) + PART_SIZE - 1) // PART_SIZE
		lbas = [self.alloc() for _ in range(parts)]

		for i, lba in enumerate(lbas):
			sec = bytearray(SECTOR)
			chunk = content[i * PART_SIZE:(i + 1) * PART_SIZE]
			sec[0:len(chunk)] = chunk
			put32(sec, 508, lbas[i + 1] if i + 1 < parts else 0)
			self.d.write(lba, sec)
			self.order_data.append(lba)

		m = bytearray(SECTOR)
		m[0:len(path)] = path
		put32(m, 128, lbas[0] if parts else 0)
		put32(m, 132, parts)
		self.d.write(mark, m)
		self.order_mark.append(mark)

		lst, slot = self.free_slot()
		buf = self.d.read(lst)
		put32(buf, slot * 4, mark)
		self.d.write(lst, buf)
		if lst not in self.order_list:
			self.order_list.append(lst)
		return parts

	def commit(self):
		# порядок: данные, марка, bitmap, и только потом список. Если прервать
		# посреди записи, файл просто не появится в списке (FS остаётся целой).
		order = []
		for lst in (self.order_data, self.order_mark, self.order_bitmap, self.order_list):
			for lba in lst:
				if lba not in order:
					order.append(lba)
		self.d.flush(order)


def main():
	args = sys.argv[1:]
	replace = "-r" in args
	if replace:
		args.remove("-r")
	if len(args) != 4:
		print("использование: matadd.py [-r] <file|disk> <место> <файл> <имя_в_MAT>", file=sys.stderr)
		sys.exit(2)
	mode, place, src, name = args

	if mode == "file":
		target = place
	elif mode == "disk":
		target = place if place.startswith("/") else "/dev/" + place
	else:
		die("режим должен быть file или disk")

	if not os.path.exists(target):
		die(target + " не существует")
	if mode == "disk" and not os.path.exists(target):
		die("нет такого устройства")

	try:
		with open(src, "rb") as f:
			content = f.read()
	except OSError as e:
		die("не прочитать файл: " + str(e))

	bname = name.encode("utf-8")
	if not bname:
		die("пустое имя")
	if len(bname) > MAX_NAME:
		die("имя длиннее %d байт" % MAX_NAME)

	mat = Mat(Disk(target))
	parts = mat.add(bname, content, replace)
	mat.commit()
	print("готово: %s -> %s (метка диска \"%s\"), %d байт, %d частей" % (src, name, mat.label, len(content), parts))


main()