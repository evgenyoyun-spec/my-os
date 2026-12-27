# Инструменты и флаги компиляции
ASM = nasm
CC = gcc
LD = ld
QEMU = qemu-system-x86_64

CFLAGS = -m32 -ffreestanding -fno-pic -Wall -Wextra -c
LDFLAGS = -m elf_i386 -T linker.ld

# Список всех Си-файлов ядра (при добавлении нового .c файла просто впишите его сюда!)
C_SOURCES = kernel.c heap.c task.c spinlock.c paging.c ata.c fs.c gdt_tss.c
C_OBJECTS = $(C_SOURCES:.c=.o)

# Итоговый образ диска
IMAGE = os-image.bin

# Цель по умолчанию (срабатывает при простом вводе `make`)
all: $(IMAGE)

# Склейка загрузчика и ядра в образ диска размером 30 КБ
$(IMAGE): boot.bin kernel.bin app.bin
	cat boot.bin kernel.bin > $(IMAGE)
	truncate -s 65536 $(IMAGE)
	python3 install_app.py

app.bin:
	$(ASM) -f bin app.asm -o app.bin



# Компиляция 16-битного загрузчика
boot.bin: boot.asm
	$(ASM) -f bin boot.asm -o boot.bin

# Линковка ядра (interrupts.o ОБЯЗАТЕЛЬНО идет первым, чтобы _start попал на 0x1000!)
kernel.bin: interrupts.o $(C_OBJECTS) linker.ld
	$(LD) $(LDFLAGS) interrupts.o $(C_OBJECTS) -o kernel.bin

# Компиляция ассемблерных прерываний
interrupts.o: interrupts.asm
	$(ASM) -f elf32 interrupts.asm -o interrupts.o

# Универсальное правило компиляции любого .c файла в .o файл
%.o: %.c
	$(CC) $(CFLAGS) $< -o $@

# Сборка и мгновенный запуск в QEMU
run: $(IMAGE)
	$(QEMU) -drive format=raw,file=$(IMAGE)

# Запуск в режиме отладки GDB (замораживает ЦП на первом такте BIOS и ждет подключения gdb)
debug: $(IMAGE)
	$(QEMU) -s -S -drive format=raw,file=$(IMAGE) &
	gdb -ex "target remote localhost:1234" -ex "set architecture i386" -ex "break main" -ex "continue"

# Очистка всех временных файлов сборки
clean:
	rm -f *.bin *.o

