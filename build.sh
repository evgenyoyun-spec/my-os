nasm -f bin boot.asm -o boot.bin
nasm -f elf32 interrupts.asm -o interrupts.o
gcc -m32 -ffreestanding -fno-pic -c kernel.c -o kernel.o
gcc -m32 -ffreestanding -fno-pic -c heap.c -o heap.o
gcc -m32 -ffreestanding -fno-pic -c task.c -o task.o
gcc -m32 -ffreestanding -fno-pic -c spinlock.c -o spinlock.o
gcc -m32 -ffreestanding -fno-pic -c paging.c -o paging.o

ld -m elf_i386 -T linker.ld interrupts.o kernel.o heap.o task.o spinlock.o paging.o -o kernel.bin

cat boot.bin kernel.bin > os-image.bin
truncate -s 30720 os-image.bin
qemu-system-x86_64 -drive format=raw,file=os-image.bin

