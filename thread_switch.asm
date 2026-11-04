[bits 32]
section .text

; void thread_switch(u32 *save_esp_to, u32 new_esp);
;
; Сохраняет регистры текущего потока на его собственном стеке, запоминает
; итоговый esp в *save_esp_to, переключается на стек new_esp и восстанавливает
; регистры потока, которому он принадлежит. Сегменты не трогаем - в системе
; один плоский GDT (см. boot.asm), все потоки работают в одних и тех же
; cs/ds/es/ss. eax/ecx/edx не сохраняются - по cdecl они и так считаются
; "побитыми вызовом", как при обычном вызове функции.
;
; Если целевой стек никогда не исполнялся, на нём заранее подготовлен
; поддельный кадр (см. thread_spawn в lib/thread.cpp) - pop'ы просто
; выставят стартовые значения, а ret уйдёт на thread_trampoline.
GLOBAL thread_switch
thread_switch:
    push ebp
    push ebx
    push esi
    push edi
    pushfd

    mov eax, [esp+24]      ; save_esp_to: 2 аргумента + адрес возврата = +12, плюс 5 push'ей (20) = +24
    mov [eax], esp
    mov esp, [esp+28]      ; new_esp

    popfd
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; Точка входа нового потока. После переключения на свежий стек ebx содержит
; указатель на TCB (положен туда thread_spawn), thread_entry_c (lib/thread.cpp)
; распаковывает его, вызывает замыкание потока и затем thread_exit() - назад
; сюда он уже не возвращается, .hang ниже - просто страховка.
GLOBAL thread_trampoline
EXTERN thread_entry_c
thread_trampoline:
    push ebx
    call thread_entry_c
.hang:
    hlt
    jmp .hang
