#include "paging.h"

extern void enable_paging_asm(uint32_t page_dir_addr);
extern void print_str(const char* str);
extern void print_uint(uint32_t num);

// Каталог страниц (1024 записи по 4 байта = 4096 байт)
// Выравнивание aligned(4096) критически важно для регистра CR3!
uint32_t page_directory[1024] __attribute__((aligned(4096)));

// Первая таблица страниц (покрывает первые 4 МБ памяти: 1024 * 4096 = 4 194 304 байт)
uint32_t first_page_table[1024] __attribute__((aligned(4096)));

void init_paging(void) {
    // 1. Заполняем все 1024 записи каталога как «Отсутствует в памяти» (Not Present = 0)
    // Флаг 0x02 = Read/Write, бит 0 (Present) = 0
    for (int i = 0; i < 1024; i++) {
        page_directory[i] = 0x00000002;
    }

    // 2. Настраиваем Identity Mapping для первых 4 МБ (от 0x00000000 до 0x003FFFFF),
    // чтобы ядро (0x1000), VGA (0xB8000) и куча (0x100000) продолжили работать по своим адресам.
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t phys_addr = i * 4096;

        // Для примера: сделаем нулевую страницу (адреса 0x0000..0x0FFF) НЕДОСТУПНОЙ (Present = 0),
        // чтобы любое разыменование нулевого указателя (*((int*)0) = 1) мгновенно ловилось!
        if (i == 0) {
            first_page_table[i] = 0x00000002; // Нулевая страница всё так же закрыта
        } else {
            // Флаг 0x07 (бинарно 111b): Present + Read/Write + User (Ring 3 разрешен!)
            first_page_table[i] = phys_addr | 7;
        }
    }

    // Каталог тоже помечаем флагом 0x07 (User accessible)
    page_directory[0] = ((uint32_t)first_page_table) | 7;

    // 4. Включаем Paging в процессоре!
    enable_paging_asm((uint32_t)page_directory);
}

// Обработчик исключения Page Fault (INT 14) — аналог "Синего экрана смерти" (BSOD / Kernel Panic)
void page_fault_handler(uint32_t err_code, uint32_t fault_addr) {
    print_str("\n[KERNEL PANIC] Page Fault (INT 14)!\n");
    print_str("  Faulting Virtual Address (CR2): ");
    print_uint(fault_addr);
    print_str("\n  Reason: ");
    if (!(err_code & 0x1)) {
        print_str("Page Not Present (unmapped memory)\n");
    } else if (err_code & 0x2) {
        print_str("Write access violation (Read-Only page!)\n");
    } else {
        print_str("Protection fault\n");
    }

    print_str("System halted.\n");
    __asm__ __volatile__("cli; hlt");
    while (1);
}

