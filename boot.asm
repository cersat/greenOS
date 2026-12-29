bits 16
org 0x7C00

%ifndef KERNEL_SECTORS
%define KERNEL_SECTORS 150
%endif

KERNEL_LOAD_SEG equ 0x1000
KERNEL_ENTRY    equ 0x10000

; Переменные, которым не нужно начальное значение, живут вне сектора
boot_drive equ 0x0500         ; отсюда же диск берёт kernel (INT13h трамплин)
heads      equ 0x0502

jmp short real_start
nop
times 33 db 0

real_start:
    xor ax, ax
    mov ds, ax
    mov ss, ax                 ; до следующей команды прерываний не будет
    mov sp, 0x7C00
    sti
    jmp after
    db "SURPRISE"
after:
    
    mov [boot_drive], dl
    mov dword [0x7000], 0      ; загрузились не через UEFI (lib/HAL/hal-boot.h)
    mov si, loading_msg
    call print

    ; Без A20 .bss (она лежит с 1 МБ) попала бы на ядро
    mov ax, 0x2401
    int 0x15
    in al, 0x92
    test al, 2
    jnz .a20_on
    or al, 2
    and al, 0xFE               ; бит 0 - сброс процессора
    out 0x92, al
.a20_on:
    mov ax, 0xFFFF             ; без A20 FFFF:7E0E - это та же ячейка, что 0:7DFE
    mov es, ax
    cmp word [es:0x7E0E], 0xAA55
    je disk_error

    ; LBA есть не у всех BIOS и дисков, тогда читаем по дорожкам
    mov ah, 0x41
    mov bx, 0x55AA
    call bios_disk
    jc .geometry
    cmp bx, 0xAA55
    jne .geometry
    shr cx, 1
    jc read_kernel
.geometry:
    mov ah, 0x08
    call bios_disk
    jc disk_error
    and cx, 0x3F
    jz disk_error
    mov [spt], cx
    movzx ax, dh
    inc ax
    mov [heads], ax

; Ядро читается по одному сектору: так ни одно чтение не пересечёт
; ни дорожку, ни границу 64 КБ
read_kernel:
    mov di, 4                  ; попыток на сектор
.retry:
    dec di
    jz disk_error
    call read_sector
    jnc .next
    xor ah, ah                 ; сброс диска перед повтором
    call bios_disk
    jmp .retry
.next:
    add word [dap_seg], 0x20   ; +512 байт
    inc word [dap_lba]
    dec word [sectors_left]
    jnz read_kernel

    mov si, loaded_msg
    call print

    cli
    lgdt [gdt_descriptor]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp CODE_SEL:protected_mode

print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp print
.done: ret

; Сектор dap_lba в dap_seg:0. CF = ошибка
read_sector:
    cmp byte [spt], 0
    jne .chs
    mov ah, 0x42
    mov si, dap
    mov byte [si + 2], 1       ; после ошибки BIOS пишет сюда 0
    jmp bios_disk
.chs:
    mov ax, [dap_lba]
    xor dx, dx
    div word [spt]
    mov cx, dx
    inc cx                     ; сектор, с 1
    xor dx, dx
    div word [heads]
    mov dh, dl                 ; головка
    mov ch, al                 ; дорожка: ядро кончается задолго до 255-й
    mov es, [dap_seg]
    xor bx, bx
    mov ax, 0x0201
; INT13h с загрузочным диском
bios_disk:
    mov dl, [boot_drive]
    int 0x13
    ret

disk_error:
    mov si, error_msg
    call print
.hang: cli
    hlt
    jmp .hang

spt        dw 0                ; секторов на дорожке, 0 = читаем по LBA
sectors_left dw KERNEL_SECTORS

dap:                           ; что и куда читать, формат INT13h/42h
    dw 0x10, 1
    dw 0
dap_seg:
    dw KERNEL_LOAD_SEG
dap_lba:
    dq 1

loading_msg db 'Loading C kernel...', 0
loaded_msg  db 'Kernel loaded!', 0
error_msg   db 'Disk read error', 0

gdt_start:
gdt_descriptor:                                  ; 0x00 null: процессор его не читает,
    dw gdt_end - gdt_start - 1                   ; поэтому тут лежит сам дескриптор GDT
    dd gdt_start
    dw 0
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 11001111b, 0x00           ; 0x08 32-bit flat code
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 11001111b, 0x00           ; 0x10 32-bit flat data
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 00000000b, 0x00           ; 0x18 16-bit code, limit 64K
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 00000000b, 0x00           ; 0x20 16-bit data, limit 64K
gdt_end:

CODE_SEL equ 0x08
DATA_SEL equ 0x10
CODE16_SEL equ 0x18
DATA16_SEL equ 0x20

[bits 32]
protected_mode:
    mov ax, DATA_SEL
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    jmp KERNEL_ENTRY

times 446 - ($ - $$) db 0      ; дальше таблица разделов, код туда не влезет
times 510 - ($ - $$) db 0
dw 0xAA55