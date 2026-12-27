#include "gdt_tss.h"

// Запись в таблице GDT (8 байт)
struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_middle;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

// Аппаратная структура TSS (104 байта) — процессору отсюда нужны только ss0 и esp0!
struct tss_entry {
    uint32_t prev_tss;
    uint32_t esp0;      // Стек ядра, на который процессор переключится при выходе из Ring 3!
    uint32_t ss0;       // Сегмент стека ядра (0x10)
    uint32_t esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs, ldt;
    uint16_t trap, iomap_base;
} __attribute__((packed));

static struct gdt_entry gdt[6];
static struct gdt_ptr gp;
static struct tss_entry tss;

extern void gdt_flush(uint32_t gdt_ptr_addr);
extern void tss_flush(void);

static void gdt_set_gate(int num, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[num].base_low    = (base & 0xFFFF);
    gdt[num].base_middle = (base >> 16) & 0xFF;
    gdt[num].base_high   = (base >> 24) & 0xFF;
    gdt[num].limit_low   = (limit & 0xFFFF);
    gdt[num].granularity = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[num].access      = access;
}

void init_gdt_and_tss(void) {
    gp.limit = (sizeof(struct gdt_entry) * 6) - 1;
    gp.base  = (uint32_t)&gdt;

    gdt_set_gate(0, 0, 0, 0, 0);                // 0x00: Нулевой дескриптор
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0xCF); // 0x08: Код ядра (Ring 0)
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xCF); // 0x10: Данные ядра (Ring 0)
    gdt_set_gate(3, 0, 0xFFFFFFFF, 0xFA, 0xCF); // 0x18 (с RPL=3 -> 0x1B): Код пользователя (Ring 3)
    gdt_set_gate(4, 0, 0xFFFFFFFF, 0xF2, 0xCF); // 0x20 (с RPL=3 -> 0x23): Данные пользователя (Ring 3)

    // Инициализируем TSS
    uint8_t* ptr = (uint8_t*)&tss;
    for (uint32_t i = 0; i < sizeof(tss); i++) ptr[i] = 0;

    tss.ss0  = 0x10; // Сегмент данных ядра
    tss.esp0 = 0x90000;
    tss.iomap_base = sizeof(tss);

    // 0x28: Дескриптор TSS в GDT (флаг 0x89 = Available 32-bit TSS)
    gdt_set_gate(5, (uint32_t)&tss, sizeof(tss) - 1, 0x89, 0x00);

    gdt_flush((uint32_t)&gp);
    tss_flush();
}

// Обновляем ESP0 при каждом переключении потока в планировщике!
void set_kernel_stack(uint32_t stack) {
    tss.esp0 = stack;
}

