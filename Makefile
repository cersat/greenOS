# Makefile для greenOS - заменяет create.sh, getFiles.sh, run.sh
#
#   make create   - собрать и сформировать os-image.bin (запись на флешку: см. сообщение в конце)
#   make get      - собрать, обновить disk.img и os-image.bin (без запуска чего-либо)
#   make run      - собрать, обновить disk.img, запустить QEMU
#
# get, run и debug перед этим кладут в MAT на disk.img файл KERNEL_SUM_NAME со
# строкой - суммой секторов ядра (scripts/sectors_sum.py), через scripts/matadd.py.
# Туда же кладутся все файлы из папки insertfs/ с путём относительно неё
# (insertfs/programs/notepad.scr -> /programs/notepad.scr), существующие заменяются.
# Если MAT на disk.img ещё не отформатирован, шаг пропускается (диск форматирует
# сама greenOS при первой загрузке, сумма и файлы запишутся при следующем запуске).
#
# Make сам вызывает /bin/sh для каждого рецепта, независимо от того, какой
# интерактивный шелл (fish, bash, что угодно) используется в терминале -
# SHELL ниже явно фиксирует bash, так что поведение гарантированно одинаковое
# у всех, а не зависит от личной оболочки того, кто это запускает.

SHELL := bash
.ONESHELL:
.SHELLFLAGS := -eu -o pipefail -c
.SILENT:

# Нативный тулчейн Linux (g++ с -m32, ld с -m elf_i386).
# Если установлен кросс-компилятор i686-elf-*, можно переопределить:
#   make CXX=i686-elf-g++ LD=i686-elf-ld OBJCOPY=i686-elf-objcopy
# Нужны пакеты: g++-multilib nasm qemu-system-x86 python3
CXX ?= g++
LD ?= ld
OBJCOPY ?= objcopy
LDFLAGS := -m elf_i386 -z noexecstack

CACHE_DIR := .build_cache

# Как файл с суммой ядра называется внутри MAT
KERNEL_SUM_NAME := /krnl/checksum

# -fno-exceptions -fno-rtti      : в ядре нет рантайма для исключений и RTTI
# -fno-threadsafe-statics        : статические переменные без guard-функций (нет потоков)
# -fno-asynchronous-unwind-tables: не плодить .eh_frame, которого нет в linker.ld
CXXFLAGS := -std=gnu++20 -ffreestanding -m32 \
            -fno-exceptions -fno-rtti -fno-threadsafe-statics \
            -fno-stack-protector -fno-pic -fno-asynchronous-unwind-tables \
            -Wbuiltin-declaration-mismatch \
            -mgeneral-regs-only -mno-mmx \
            -mno-sse -mno-sse2 -Wall -Wextra -Werror \
			-Wno-volatile

.PHONY: all create get run build update-disk clean

all: build

# ---------------------------------------------------------------------------
# Общая сборка: kernel.elf -> kernel.bin, boot.bin.
# Кеширование по хешу ПОСЛЕ препроцессинга (все #include уже развёрнуты) -
# любое изменение в подключаемом .h/.inc/commands.inc само меняет хеш,
# отдельно отслеживать такие зависимости не нужно.
# ---------------------------------------------------------------------------
build:
	mkdir -p "$(CACHE_DIR)"

	hash_of() {
	    printf '%s' "$$1" | md5sum | cut -d' ' -f1
	}

	# C++: хеш вывода препроцессора (все #include развёрнуты).
	# Ассемблер (.s/.asm): g++ -E на нём выдаёт пустоту, поэтому хешируем сам файл.
	preprocessed_hash() {
	    local src="$$1"
	    case "$$src" in
	        *.cpp) $(CXX) $(CXXFLAGS) -E "$$src" 2>/dev/null | md5sum | cut -d' ' -f1 ;;
	        *)     md5sum < "$$src" | cut -d' ' -f1 ;;
	    esac
	}

	should_compile() {
	    local src="$$1"
	    local obj="$$2"
	    if [ ! -f "$$obj" ]; then
	        return 0
	    fi
	    local hash_file="$(CACHE_DIR)/$$(hash_of "$$src").md5"
	    local current_hash
	    current_hash=$$(preprocessed_hash "$$src")
	    if [ -f "$$hash_file" ] && [ "$$(cat "$$hash_file")" == "$$current_hash" ]; then
	        return 1
	    else
	        return 0
	    fi
	}

	mark_compiled() {
	    local src="$$1"
	    local hash_file="$(CACHE_DIR)/$$(hash_of "$$src").md5"
	    preprocessed_hash "$$src" > "$$hash_file"
	}

	# 1. Трамплин PM<->RM для BIOS INT13h - ассемблер, хешируем как есть
	TRAMP_HASH_FILE="$(CACHE_DIR)/$$(hash_of tramp.asm).asm.md5"
	TRAMP_CURRENT=$$(md5sum tramp.asm | cut -d' ' -f1)
	if [ ! -f lib/HAL/tramp_blob.h ] || [ ! -f "$$TRAMP_HASH_FILE" ] || [ "$$(cat "$$TRAMP_HASH_FILE")" != "$$TRAMP_CURRENT" ]; then
	    nasm -f bin tramp.asm -o tramp.bin
	    python3 scripts/gen_tramp_blob.py
	    rm -f tramp.bin
	    echo "$$TRAMP_CURRENT" > "$$TRAMP_HASH_FILE"
	    echo "tramp.asm compiled -> lib/HAL/tramp_blob.h regenerated"
	    rebuilt=1
	fi

	obj_files=()
	rebuilt=0

	# 2. Компиляция kernel.cpp (commands.inc уже учтён хешем после препроцессинга)
	KERNEL_OBJ="$(CACHE_DIR)/kernel.o"
	if should_compile "kernel.cpp" "$$KERNEL_OBJ"; then
	    $(CXX) $(CXXFLAGS) -c kernel.cpp -o "$$KERNEL_OBJ"
	    mark_compiled "kernel.cpp"
	    echo "kernel.cpp compiled"
	    rebuilt=1
	fi
	obj_files+=("$$KERNEL_OBJ")

	# 3. Компиляция файлов из lib/ и её подпапок (tramp_blob.h тоже учтён хешем bios.cpp)
	for src in lib/*.cpp lib/*/*.cpp; do
	    flat_name="$${src//\//_}"
	    obj="$(CACHE_DIR)/$${flat_name%.cpp}.o"
	    if should_compile "$$src" "$$obj"; then
	        $(CXX) $(CXXFLAGS) -c "$$src" -o "$$obj"
	        mark_compiled "$$src"
	        echo "$$src compiled"
	        rebuilt=1
	    fi
	    obj_files+=("$$obj")
	done

	# 4. Ассемблирование isr и diskcall
	ISR_OBJ="$(CACHE_DIR)/isr.o"
	if should_compile "isr.s" "$$ISR_OBJ"; then
	    nasm -f elf32 isr.s -o "$$ISR_OBJ"
	    mark_compiled "isr.s"
	    echo "isr.s compiled"
	    rebuilt=1
	fi

	DC_OBJ="$(CACHE_DIR)/diskcall.o"
	if should_compile "diskcall.asm" "$$DC_OBJ"; then
	    nasm -f elf32 diskcall.asm -o "$$DC_OBJ"
	    mark_compiled "diskcall.asm"
	    echo "diskcall.asm compiled"
	    rebuilt=1
	fi

	THREAD_OBJ="$(CACHE_DIR)/thread_switch.o"
	if should_compile "thread_switch.asm" "$$THREAD_OBJ"; then
	    nasm -f elf32 thread_switch.asm -o "$$THREAD_OBJ"
	    mark_compiled "thread_switch.asm"
	    echo "thread_switch.asm compiled"
	    rebuilt=1
	fi
	obj_files+=("$$ISR_OBJ" "$$DC_OBJ" "$$THREAD_OBJ")

	# 5. Линковка. Если ничего не перекомпилировалось, а linker.ld и список
	# объектников те же - берём kernel.elf/kernel.bin из кеша вместо линковки.
	link_sig=$$( { cat linker.ld; printf '%s\n' "$${obj_files[@]}"; } | md5sum | cut -d' ' -f1 )
	if [ "$$rebuilt" -eq 0 ] \
	   && [ -f "$(CACHE_DIR)/link.sig" ] && [ "$$(cat "$(CACHE_DIR)/link.sig")" == "$$link_sig" ] \
	   && [ -f "$(CACHE_DIR)/kernel.elf" ] && [ -f "$(CACHE_DIR)/kernel.bin" ]; then
	    cp "$(CACHE_DIR)/kernel.elf" kernel.elf
	    cp "$(CACHE_DIR)/kernel.bin" kernel.bin
	    echo "link: restored from cache"
	else
	    $(LD) $(LDFLAGS) -T linker.ld -o kernel.elf "$${obj_files[@]}"
	    $(OBJCOPY) -O binary kernel.elf kernel.bin
	    cp kernel.elf "$(CACHE_DIR)/kernel.elf"
	    cp kernel.bin "$(CACHE_DIR)/kernel.bin"
	    echo "$$link_sig" > "$(CACHE_DIR)/link.sig"
	fi

	kernel_size=$$(stat -c%s kernel.bin)
	kernel_sectors=$$(( (kernel_size + 511) / 512 ))
	if [ "$$kernel_sectors" -gt 298 ]; then
	    echo "ядро не влезает до MAT: $$kernel_sectors секторов из 298"
	    exit 1
	fi

	# 6. Сборка boot.asm - зависит от размера kernel.bin, кеш тут не подходит
	nasm -f bin -d KERNEL_SECTORS=$${kernel_sectors} boot.asm -o boot.bin

	echo "kernel.bin size: $${kernel_size} bytes ($${kernel_sectors} sectors)"

# ---------------------------------------------------------------------------
# Общий шаг: записать boot.bin+kernel.bin в disk.img (создать, если его нет)
# ---------------------------------------------------------------------------
update-disk: build
	if [ ! -f disk.img ]; then
	    dd if=/dev/zero of=disk.img bs=1M count=64 status=none
	fi
	dd if=boot.bin of=disk.img conv=notrunc status=none
	dd if=kernel.bin of=disk.img bs=512 seek=1 conv=notrunc status=none
	echo "Updated disk.img"

	# Сумма секторов ядра -> строка в MAT (сектор 299 - заголовок MAT, tr убирает
	# нулевые байты, чтобы bash не ругался на неотформатированный диск)
	if [ "$$(dd if=disk.img bs=1 skip=$$((299 * 512)) count=3 status=none | tr -d '\0')" == "MAT" ]; then
	    printf '%s' "$$(python3 scripts/sectors_sum.py)" > "$(CACHE_DIR)/kernel.sum"
	    python3 scripts/matadd.py -r file disk.img "$(CACHE_DIR)/kernel.sum" "$(KERNEL_SUM_NAME)"
	    # Файлы из insertfs/ -> MAT с тем же путём (с / в начале)
	    if [ -d insertfs ]; then
	        while IFS= read -r -d '' f; do
	            python3 scripts/matadd.py -r file disk.img "$$f" "/$${f#insertfs/}"
	        done < <(find insertfs -type f -print0 | sort -z)
	    fi
	else
	    echo "MAT на disk.img не отформатирован - сумма ядра и файлы из insertfs не записаны"
	fi

# ---------------------------------------------------------------------------
# make create - аналог create.sh: os-image.bin
# ---------------------------------------------------------------------------
create: build
	cat boot.bin kernel.bin > os-image.bin
	rm -f kernel.bin boot.bin kernel.elf
	echo "built os-image.bin"
	echo "запись на флешку: sudo dd if=os-image.bin of=/dev/sdX bs=4M conv=fsync status=progress"
	echo "finished create"

# ---------------------------------------------------------------------------
# make get - аналог getFiles.sh: обновить disk.img и os-image.bin
# ---------------------------------------------------------------------------
get: update-disk
	cat boot.bin kernel.bin > os-image.bin
	echo "Updated os-image.bin"
	rm -f boot.bin kernel.bin kernel.elf

# ---------------------------------------------------------------------------
# make run - аналог run.sh: обновить disk.img, запустить QEMU
# QEMU -monitor stdio требует полноценный интерактивный терминал - </dev/tty
# привязывает stdin напрямую к реальному tty в обход того, как make сам
# передаёт stdin рецептам.
# ---------------------------------------------------------------------------
run: update-disk
	qemu-system-i386 \
	  -drive format=raw,file=disk.img \
	  -D qemu.log -monitor stdio -d int \
	  -serial file:serial.log < /dev/tty
	rm -f *.bin kernel.elf
	echo "emulation ended"

debug: update-disk
	qemu-system-i386 \
	  -drive format=raw,file=disk.img \
	  -D qemu.log -monitor stdio \
	  -d int -s -S -serial file:serial.log < /dev/tty
	rm -f *.bin kernel.elf
	echo "emulation ended"

clean:
	rm -rf "$(CACHE_DIR)" *.bin *.elf lib/HAL/tramp_blob.h