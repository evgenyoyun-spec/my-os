[BITS 32]

start:
    call get_eip
get_eip:
    pop esi
    add esi, (msg - get_eip)

    mov ecx, 3
.loop:
    push ecx

    ; Syscall #1: sys_print(msg)
    mov eax, 1                  ; Номер системного вызова = 1 (print)
    mov ebx, esi                ; Аргумент EBX = адрес строки msg
    int 0x80                    ; Переход из Ring 3 в Ring 0!

    ; Syscall #2: sys_sleep(100)
    mov eax, 2                  ; Номер системного вызова = 2 (sleep)
    mov ebx, 100                ; Аргумент EBX = 100 тиков (1 секунда)
    int 0x80

    pop ecx
    loop .loop

    ; Syscall #3: sys_exit() — легальное завершение процесса из Ring 3!
    mov eax, 3
    int 0x80

msg db '[Ring 3 User App] Hello via int 0x80 syscall! Protected mode works!', 10, 0

