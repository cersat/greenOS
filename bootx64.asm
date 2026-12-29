; Загрузчик для UEFI, собирается в \EFI\BOOT\BOOTX64.EFI. Делает то же, что boot.asm для BIOS:
; читает ядро с того же диска, спускается из 64 бит в 32 и прыгает в ядро.
; Что ядро ждёт на входе, описано в lib/HAL/hal-boot.h

%define KERNEL_SECTORS 298          ; всё место до MAT
%define KERNEL_SIZE    (KERNEL_SECTORS * 512)
%define KERNEL_ENTRY   0x10000
%define LOW            0x7000       ; сюда ложатся boot_info и GDT
; BSS_END (конец .bss ядра) передаёт Makefile. Стек идёт сразу за ней, а не в 0x90000, как
; в boot.asm: верх первого мегабайта прошивки UEFI часто держат себе
%define STACK_TOP      ((BSS_END + 0x10FFF) & ~0xFFF)

; Наша память: ядро, пока его место занято прошивкой, и всё, куда мы пишем
%define BUF_LOW   0x26000
%define BUF_TAIL  0x26800
%define BUF_PATH  0x27000
%define BUF_MAP   0x28000
%define BUF_END   0x40000

; Сдвиги функций в таблицах UEFI
%define ST_CONOUT      64
%define ST_BOOT        96
%define ST_TABLES      104          ; число таблиц и их список
%define BS_ALLOC_PAGES 40
%define BS_MEMORY_MAP  56
%define BS_PROTOCOL    152          ; HandleProtocol
%define BS_LOCATE_PATH 184          ; LocateDevicePath
%define BS_EXIT        232          ; ExitBootServices
%define BS_STALL       248
%define BS_LOCATE      320          ; LocateProtocol

[bits 64]
org 0
; ---------- заголовок PE ----------
    db "MZ"
    times 0x3C - ($ - $$) db 0
    dd pe
pe: db "PE", 0, 0
    dw 0x8664, 1                    ; x64, одна секция
    dd 0, 0, 0
    dw sections - optional, 0x0022  ; программа, можно грузить куда угодно
optional:
    dw 0x020B, 0                    ; 64-битная
    dd code_size, 0, 0
    dd 0x1000, 0x1000               ; вход и начало кода
    dq 0                            ; желаемый адрес
    dd 0x1000, 0x200                ; выравнивание в памяти и в файле
    dd 0, 0, 0, 0
    dd 0x2000, 0x200, 0             ; размер в памяти, размер заголовков
    dw 10, 0                        ; приложение UEFI
    dq 0, 0, 0, 0
    dd 0, 16
    times 16 dq 0
sections:
    db ".text", 0, 0, 0
    dd code_size, 0x1000, code_size, 0x200, 0, 0, 0
    dd 0x60000020                   ; код, чтение и выполнение
    times 0x200 - ($ - $$) db 0

; ---------- 64 бита, UEFI работает ----------
; rbx = BootServices, rbp = наша память, r12 = система, r13 = мы сами, r14 = чем занята память
start:
    jmp after
    db "SURPRISE"
after:
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    sub rsp, 96                     ; 32 байта требует UEFI, дальше 5-й аргумент и переменные
%define ARG5     [rsp + 32]
%define VAR      rsp + 40
%define MAP_SIZE rsp + 48
%define MAP_KEY  rsp + 56
%define DESC     rsp + 64
%define DESC_VER rsp + 72
    mov r13, rcx
    mov r12, rdx
    mov rbx, [rdx + ST_BOOT]
    lea rdx, [rel loading_msg]
    call print

    ; Память ниже 4 ГБ: из неё будем работать в 32 битах
    mov ecx, 1                      ; не выше адреса в VAR
    mov edx, 1                      ; тип "код загрузчика"
    mov r8d, BUF_END / 4096
    lea r9, [VAR]
    mov eax, 0xFFFFFFFF
    mov [r9], rax
    call [rbx + BS_ALLOC_PAGES]
    lea rdx, [rel memory_msg]
    test rax, rax
    jnz fail
    mov rbp, [VAR]
    cmp ebp, STACK_TOP              ; если нам досталось место самого ядра
    jb fail

    ; Мы лежим в разделе FAT, а ядро - в начале всего диска. Путь к диску - это путь
    ; к разделу без последнего звена
    mov rcx, r13
    lea rdx, [rel loaded_image]
    call protocol
    jnz disk_error
    mov rcx, [rax + 24]             ; устройство, с которого нас загрузили
    lea rdx, [rel device_path]
    call protocol
    jnz disk_error
    mov rsi, rax
    lea rdi, [rbp + BUF_PATH]
.node:
    cmp byte [rsi], 0x7F            ; путь кончился, а раздела в нём нет
    je disk_error
    cmp word [rsi], 0x0104          ; раздел диска
    je .cut
    movzx ecx, word [rsi + 2]
    rep movsb
    jmp .node
.cut:
    mov dword [rdi], 0x0004FF7F     ; конец пути
    lea rcx, [rel block_io]
    lea rdx, [VAR]
    lea r8, [rsp + 80]
    lea rax, [rbp + BUF_PATH]
    mov [rdx], rax
    call [rbx + BS_LOCATE_PATH]
    test rax, rax
    jnz disk_error
    mov rcx, [rsp + 80]
    lea rdx, [rel block_io]
    call protocol
    jnz disk_error

    mov r10, [rax + 8]              ; сведения о диске
    cmp dword [r10 + 12], 512
    jne disk_error
    mov rcx, rax
    mov edx, [r10]
    mov r8d, 1                      ; ядро лежит с сектора 1
    mov r9d, KERNEL_SIZE
    mov ARG5, rbp
    call [rax + 24]
    test rax, rax
    jnz disk_error

    ; Экран
    lea rcx, [rel graphics]
    xor edx, edx
    lea r8, [VAR]
    call [rbx + BS_LOCATE]
    lea rdx, [rel screen_msg]
    test rax, rax
    jnz fail
    mov rax, [VAR]
    mov rax, [rax + 24]             ; текущий режим
    mov rcx, [rax + 8]              ; его описание
    mov r8, [rax + 24]              ; адрес кадра
    cmp dword [rcx + 12], 2         ; 0 = RGB, 1 = BGR, остальное ядро не умеет
    jae fail
    lea rsi, [rel low_start]
    lea rdi, [rbp + BUF_LOW]
    mov r9, rdi
    push rcx
    mov ecx, low_size
    rep movsb
    pop rcx
    mov [r9 + 4], r8
    mov eax, [rcx + 32]
    shl eax, 2
    mov [r9 + 12], eax              ; байт в строке
    mov rax, [rcx + 4]
    mov [r9 + 16], rax              ; ширина и высота
    mov eax, [rcx + 12]
    xor eax, 1
    mov [r9 + 24], eax              ; 1 = RGB

    ; Таблицы ACPI: новая версия или, если её нет, старая
    lea rdi, [rel acpi2]
    call find_table
    jz .acpi
    lea rdi, [rel acpi1]
    call find_table
.acpi:
    mov [r9 + 28], eax

    lea rsi, [rel tail]
    lea rdi, [rbp + BUF_TAIL]
    mov ecx, tail_size
    rep movsb

    ; Прошивка отпускает нас, только если карта памяти свежая. Если не успели - ещё раз
.exit:
    lea rcx, [MAP_SIZE]
    mov qword [rcx], BUF_END - BUF_MAP
    lea rdx, [rbp + BUF_MAP]
    lea r8, [MAP_KEY]
    lea r9, [DESC]
    lea rax, [DESC_VER]
    mov ARG5, rax
    call [rbx + BS_MEMORY_MAP]
    lea rdx, [rel map_msg]
    test rax, rax
    jnz fail
    call check_memory
    jnz busy
    mov rcx, r13
    mov rdx, [MAP_KEY]
    call [rbx + BS_EXIT]
    test rax, rax
    jnz .exit

    ; Вниз, в 32 бита
    cli
    lea rax, [rbp + BUF_LOW + gdt - low_start]
    mov word [VAR], gdt_size - 1
    mov [VAR + 2], rax
    lgdt [VAR]
    lea rax, [rbp + BUF_TAIL]
    push 0x08
    push rax
    o64 retf

; Протокол rdx у устройства rcx -> rax. ZF = нашёлся
protocol:
    sub rsp, 40
    lea r8, [rsp + 32]
    call [rbx + BS_PROTOCOL]
    test rax, rax
    mov rax, [rsp + 32]
    lea rsp, [rsp + 40]             ; add испортил бы ZF
    ret

; Таблица прошивки с номером [rdi] -> eax, ZF = есть. Иначе 0
find_table:
    mov rcx, [r12 + ST_TABLES]
    mov rdx, [r12 + ST_TABLES + 8]
    mov r10, [rdi]
    mov r11, [rdi + 8]
.next:
    xor eax, eax
    sub rcx, 1
    jb .none
    add rdx, 24
    cmp r10, [rdx - 24]
    jne .next
    cmp r11, [rdx - 16]
    jne .next
    mov rax, [rdx - 8]
    mov rcx, rax
    shr rcx, 32                     ; выше 4 ГБ ядру не дотянуться
    jnz .next
    ret
.none:
    or ecx, 1
    ret

print:
    sub rsp, 40
    mov rcx, [r12 + ST_CONOUT]
    call [rcx + 8]
    add rsp, 40
    ret

; Свободно ли всё, что займёт ядро. ZF = да, иначе r14 = адрес занятого куска | его тип
check_memory:
    lea rsi, [rel ranges]
.range:
    mov r8d, [rsi]                  ; начало
    mov r9d, [rsi + 4]              ; конец
    mov r10, r9
    sub r10, r8                     ; сколько ещё не нашли
    lea r14, [r8 + 0xFFF]           ; тип FFF = такой памяти нет в карте
    lea rdi, [rbp + BUF_MAP]
    mov r11, rdi
    add r11, [MAP_SIZE + 8]         ; +8: адрес возврата
.desc:
    mov rax, [rdi + 8]
    mov rcx, [rdi + 24]
    shl rcx, 12
    add rcx, rax
    cmp rax, r8                     ; общая часть куска и нашего места
    cmovb rax, r8
    cmp rcx, r9
    cmova rcx, r9
    sub rcx, rax
    jbe .next
    mov edx, [rdi]
    cmp edx, 7                      ; свободна
    je .good
    lea eax, [rdx - 1]              ; 1-4 - программы и сама прошивка, после выхода не нужны
    cmp eax, 3
    jbe .good
    mov r14, [rdi + 8]
    or r14, rdx
    jmp .next
.good:
    sub r10, rcx
.next:
    add rdi, [DESC + 8]
    cmp rdi, r11
    jb .desc
    test r10, r10
    jnz .done
    add rsi, 8
    cmp dword [rsi], 0
    jne .range
.done: ret

; Написать r14 шестнадцатеричным
busy:
    lea rdx, [rel busy_msg]
    call print
    lea rdi, [rbp + BUF_PATH]
    mov rdx, rdi
    mov ecx, 16
.digit:
    rol r14, 4
    mov eax, r14d
    and eax, 15
    cmp al, 10
    jb .put
    add al, 'A' - '0' - 10
.put:
    add al, '0'
    stosw
    loop .digit
    mov dword [rdi], 0
    jmp fail

disk_error:
    lea rdx, [rel error_msg]
; Показать rdx и через 5 секунд вернуться в прошивку
fail:
    call print
    mov ecx, 5000000
    call [rbx + BS_STALL]
    mov rax, 0x8000000000000001
    add rsp, 96
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret

; ---------- 32 бита, UEFI уже нет. Работает из нашей памяти, ebp = её начало ----------
[bits 32]
tail:
    mov eax, 0x10
    mov ds, eax
    mov es, eax
    mov fs, eax
    mov gs, eax
    mov ss, eax
    mov eax, cr0
    and eax, 0x7FFFFFFF             ; страницы выключить
    mov cr0, eax
    mov ecx, 0xC0000080             ; и 64-битный режим вместе с ними
    rdmsr
    and ah, 0xFE
    wrmsr
    xor eax, eax
    mov cr4, eax
    mov esp, STACK_TOP

    cld
    mov esi, ebp
    mov edi, KERNEL_ENTRY
    mov ecx, KERNEL_SIZE / 4
    rep movsd
    lea esi, [ebp + BUF_LOW]
    mov edi, LOW
    mov ecx, low_size
    rep movsb
    lgdt [LOW + gdt_descriptor - low_start]
    jmp 0x08:KERNEL_ENTRY
tail_size equ $ - tail

; ---------- данные ----------
align 8
low_start:                          ; struct boot_info из lib/HAL/hal-boot.h
    db "UEFI"
    dd 0, 0, 0, 0, 0, 0, 0
gdt:                                ; как в boot.asm
    dq 0
    dq 0x00CF9A000000FFFF           ; 0x08 код
    dq 0x00CF92000000FFFF           ; 0x10 данные
gdt_size equ $ - gdt
gdt_descriptor:
    dw gdt_size - 1
    dd LOW + gdt - low_start
low_size equ $ - low_start

ranges:                             ; что займёт ядро
    dd LOW, LOW + 0x1000
    dd KERNEL_ENTRY, KERNEL_ENTRY + KERNEL_SIZE
    dd 0x100000, STACK_TOP
    dd 0

loaded_image: dd 0x5B1B31A1, 0x11D29562, 0xA0003F8E, 0x3B7269C9
device_path:  dd 0x09576E91, 0x11D26D3F, 0xA000398E, 0x3B7269C9
block_io:     dd 0x964E5B21, 0x11D26459, 0xA000398E, 0x3B7269C9
acpi2:        dd 0x8868E871, 0x11D3E4F1, 0x800022BC, 0x81883CC7
acpi1:        dd 0xEB9D2D30, 0x11D32D88, 0x9000169A, 0x4DC13F27
graphics:     dd 0x9042A9DE, 0x4A3823DC, 0xDE7AFB96, 0x6A5180D0

loading_msg dw __utf16__('Loading C kernel...'), 13, 10, 0
error_msg   dw __utf16__('Disk read error'), 13, 10, 0
screen_msg  dw __utf16__('No linear framebuffer'), 13, 10, 0
memory_msg  dw __utf16__('No memory below 4 GB'), 13, 10, 0
map_msg     dw __utf16__('No memory map'), 13, 10, 0
busy_msg    dw __utf16__('Memory for the kernel is busy: '), 0

align 512
code_size equ $ - start
