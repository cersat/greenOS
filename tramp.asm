; tramp.asm — real-mode трамплин для вызова прерываний BIOS (greenOS)
; BIOS (SeaBIOS) внутри прерывания делает свой lgdt и не
; восстанавливает наш — поэтому перед возвратом в protected mode мы
; перезагружаем СВОЮ копию GDT, которая едет прямо здесь (org 0x2000 известен).
[bits 16]
[org 0x2000]

tramp:
    ; --- сюда прыгаем из 32-bit PM, CS=0x18 (16-bit code) ---
    cli                      ; прерывания выключены на всё время BIOS-вызова
                             ; (иначе IRQ попадёт в реальную IVT и клавиатура зависнет)
    mov ax, 0x20            ; DATA16_SEL
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7000          ; стек внутри 64K лимита 16-битного сегмента

    ; замаскировать все IRQ на ведущем PIC (запомнить прежнюю маску в [0x500E]):
    ; даже если BIOS сам включит прерывания внутри вызова, они не придут,
    ; а пришедшие за это время будут доставлены уже после возврата в PM
    in al, 0x21
    mov [0x500E], al
    mov al, 0xFF
    out 0x21, al

    mov eax, cr0
    and al, 0xFE             ; PE=0 -> real mode
    mov cr0, eax
    jmp 0x0000:real

real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7000

    lidt [rm_idtr]           ; вернуть реальную IVT (BIOS её ждёт)

    ; регистры лежат в 0x5030 в порядке popa, за ними es, номер прерывания и CF
    ; (struct bios_regs в lib/HAL/bios/bioscall.h)
    mov al, [0x5042]
    mov [.number + 1], al     ; номер прерывания вписываем прямо в команду
    mov es, [0x5040]
    mov sp, 0x5030
    popa
    mov sp, 0x7000
    jmp .number               ; чтобы процессор перечитал исправленную команду
.number:
    int 0

    cli
    mov [cs:0x5040], es
    setc [cs:0x5043]
    mov sp, 0x5040
    pusha                     ; ответ BIOS - на то же место
    mov sp, 0x7000
    xor ax, ax
    mov ds, ax

    mov al, [0x500E]          ; вернуть маску PIC, какой она была до вызова
    out 0x21, al

    ; --- восстановить НАШУ GDT (BIOS её затоптала) ---
    xor ax, ax
    mov ds, ax
    lgdt [my_gdt_desc]

    mov eax, cr0
    or  al, 1                 ; PE=1
    mov cr0, eax

    ; jmp far dword [0x5004] -> селектор:офсет заполнены bios_call() перед вызовом
    db 0x66, 0xFF, 0x2E
    dw 0x5004

align 8
my_gdt:
    dq 0x0000000000000000
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 11001111b, 0x00   ; 0x08 32-bit flat code
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 11001111b, 0x00   ; 0x10 32-bit flat data
    dw 0xFFFF, 0x0000
    db 0x00, 10011010b, 00000000b, 0x00   ; 0x18 16-bit code
    dw 0xFFFF, 0x0000
    db 0x00, 10010010b, 00000000b, 0x00   ; 0x20 16-bit data
my_gdt_end:

my_gdt_desc:
    dw my_gdt_end - my_gdt - 1
    dd my_gdt                 ; org 0x2000 -> абсолютный линейный адрес верный

align 4
rm_idtr:
    dw 0x03FF
    dd 0x00000000