#include "ata.h"

// Порты ввода-вывода (8-битные и 16-битные)
static inline void outb(uint16_t port, uint8_t val) {
    __asm__ __volatile__ ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ __volatile__ ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline uint16_t inw(uint16_t port) {
    uint16_t ret;
    __asm__ __volatile__ ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void outw(uint16_t port, uint16_t val) {
    __asm__ __volatile__ ("outw %0, %1" : : "a"(val), "Nd"(port));
}

// Ожидание, пока контроллер диска снимет флаг BSY (бит 7 = 0x80)
static void ata_wait_bsy(void) {
    while (inb(0x1F7) & 0x80) {
        __asm__ __volatile__("pause");
    }
}

// Ожидание, пока диск выставит флаг готовности данных DRQ (бит 3 = 0x08)
static void ata_wait_drq(void) {
    while (!(inb(0x1F7) & 0x08)) {
        __asm__ __volatile__("pause");
    }
}

// Чтение одного сектора (512 байт) по номеру LBA в буфер в ОЗУ
void ata_read_sector(uint32_t lba, uint8_t* buffer) {
    ata_wait_bsy();

    // 1. Выбираем Primary Master (0xE0) и передаем старшие 4 бита адреса LBA
    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, 1);                          // Количество секторов = 1
    outb(0x1F3, (uint8_t)(lba & 0xFF));      // LBA биты 0..7
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));  // LBA биты 8..15
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF)); // LBA биты 16..23
    outb(0x1F7, 0x20);                       // Команда 0x20: READ SECTORS

    ata_wait_bsy();
    ata_wait_drq();

    // 2. Вычитываем 256 16-битных слов (512 байт) из порта данных 0x1F0
    uint16_t* ptr = (uint16_t*)buffer;
    for (int i = 0; i < 256; i++) {
        ptr[i] = inw(0x1F0);
    }
}

// Запись одного сектора (512 байт) из буфера в ОЗУ на диск по номеру LBA
void ata_write_sector(uint32_t lba, const uint8_t* buffer) {
    ata_wait_bsy();

    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, 1);
    outb(0x1F3, (uint8_t)(lba & 0xFF));
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x30);                       // Команда 0x30: WRITE SECTORS

    ata_wait_bsy();
    ata_wait_drq();

    // Записываем 256 16-битных слов в порт 0x1F0
    const uint16_t* ptr = (const uint16_t*)buffer;
    for (int i = 0; i < 256; i++) {
        outw(0x1F0, ptr[i]);
    }

    // Команда 0xE7 (CACHE FLUSH): заставляем диск физически сбросить кэш на пластины/флеш
    outb(0x1F7, 0xE7);
    ata_wait_bsy();
}

