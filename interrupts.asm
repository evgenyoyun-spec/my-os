[BITS 32]
[EXTERN main]
[EXTERN schedule]
[EXTERN keyboard_handler_main]
[EXTERN page_fault_handler]
[EXTERN syscall_dispatcher]     ; Диспетчер системных вызовов на Си
[GLOBAL _start]
[GLOBAL irq0_handler]
[GLOBAL irq1_handler]
[GLOBAL isr14_handler]
[GLOBAL syscall_handler]        ; Обработчик int 0x80
[GLOBAL load_idt]
[GLOBAL enable_paging_asm]
[GLOBAL gdt_flush]
[GLOBAL tss_flush]

_start:
    call main
    jmp $

gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]
    mov ax, 0x10                ; Сегмент данных ядра
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.flush             ; Дальний прыжок в сегмент кода ядра
.flush:
    ret

tss_flush:
    mov ax, 0x28                ; Селектор TSS в GDT (5-я запись * 8 = 0x28)
    ltr ax                      ; Инструкция Load Task Register!
    ret

load_idt:
    mov edx, [esp + 4]
    lidt [edx]
    sti
    ret

enable_paging_asm:
    mov eax, [esp + 4]
    mov cr3, eax
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax
    ret

; --- Обработчик системного вызова int 0x80 ---
syscall_handler:
    ; Сохраняем сегменты пользователя и ставим сегменты ядра (0x10)
    push ds
    push es
    push fs
    push gs
    pushad

    mov cx, 0x10
    mov ds, cx
    mov es, cx

    ; Передаем в syscall_dispatcher(eax_num, ebx_arg)
    push ebx                    ; 2-й аргумент (EBX)
    push eax                    ; 1-й аргумент (EAX — номер вызова)
    call syscall_dispatcher
    add esp, 8

    popad
    pop gs
    pop fs
    pop es
    pop ds
    iretd                       ; Возврат обратно в Ring 3!

isr14_handler:
    pushad
    mov eax, cr2
    push eax
    mov eax, [esp + 36]
    push eax
    call page_fault_handler
    add esp, 8
    popad
    add esp, 4
    iretd

irq0_handler:
    pushad
    push esp
    call schedule
    mov esp, eax
    popad
    iretd

irq1_handler:
    pushad
    call keyboard_handler_main
    popad
    iretd

