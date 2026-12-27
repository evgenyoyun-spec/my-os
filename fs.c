#include "fs.h"
#include "ata.h"
#include "heap.h"
#include "task.h"

#define FS_MAGIC         0x4D594653 // "MYFS" в hex
#define FS_TABLE_SECTOR  100        // Сектор №100 хранит таблицу файлов (512 байт)
#define FS_DATA_START    101        // Сектора 101..107 хранят содержимое файлов
#define MAX_FILES        7          // 7 записей * 64 байта + 64 байта заголовок = 512 байт!

extern void print_str(const char* str);
extern void print_uint(uint32_t num);
extern void print_char(char c);

// Запись об одном файле в таблице (ровно 64 байта)
typedef struct {
    char     name[32];    // Имя файла (до 31 символа)
    uint32_t size;        // Размер текста в байтах
    uint32_t sector;      // Номер сектора на диске, где лежат данные
    uint8_t  used;        // 1 — файл существует, 0 — слот свободен
    uint8_t  reserved[23];
} __attribute__((packed)) fs_entry_t;

// Весь 100-й сектор диска (ровно 512 байт)
typedef struct {
    uint32_t   magic;             // Сигнатура 0x4D594653 ("MYFS")
    uint8_t    reserved[60];      // Выравнивание заголовка до 64 байт
    fs_entry_t files[MAX_FILES];  // 7 файлов * 64 байта = 448 байт
} __attribute__((packed)) fs_table_t;

static fs_table_t fs_table;

static int fs_strcmp(const char* s1, const char* s2) {
    int i = 0;
    while (s1[i] != '\0' && s2[i] != '\0') {
        if (s1[i] != s2[i]) return 0;
        i++;
    }
    return s1[i] == s2[i];
}

static void fs_strcpy(char* dst, const char* src, int max_len) {
    int i = 0;
    while (src[i] != '\0' && i < max_len - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t fs_strlen(const char* s) {
    uint32_t len = 0;
    while (s[len] != '\0') len++;
    return len;
}

// Сохраняем обновленную таблицу файлов на диск в сектор №100
static void fs_sync(void) {
    ata_write_sector(FS_TABLE_SECTOR, (const uint8_t*)&fs_table);
}

// Форматирование: создаем пустую таблицу с сигнатурой MYFS
void fs_format(void) {
    uint8_t* ptr = (uint8_t*)&fs_table;
    for (int i = 0; i < 512; i++) ptr[i] = 0;

    fs_table.magic = FS_MAGIC;
    for (int i = 0; i < MAX_FILES; i++) {
        fs_table.files[i].used = 0;
        fs_table.files[i].sector = FS_DATA_START + i; // Жестко привязываем сектор 101..107 к слоту
    }
    fs_sync();
    print_str("Disk formatted with MyFS (7 file slots ready).\n");
}

// Загрузка таблицы файлов при старте ОС
void fs_init(void) {
    ata_read_sector(FS_TABLE_SECTOR, (uint8_t*)&fs_table);
    if (fs_table.magic != FS_MAGIC) {
        // Если диск еще ни разу не форматировался — форматируем автоматически!
        fs_format();
    }
}

void fs_ls(void) {
    print_str("NAME                            SIZE      SECTOR\n");
    print_str("------------------------------------------------\n");
    int count = 0;
    for (int i = 0; i < MAX_FILES; i++) {
        if (fs_table.files[i].used) {
            print_str(fs_table.files[i].name);
            int len = fs_strlen(fs_table.files[i].name);
            for (int s = len; s < 32; s++) print_char(' ');

            print_uint(fs_table.files[i].size);
            print_str(" B     ");
            print_uint(fs_table.files[i].sector);
            print_char('\n');
            count++;
        }
    }
    if (count == 0) {
        print_str("<Directory is empty>\n");
    }
}

void fs_write(const char* filename, const char* text) {
    if (filename[0] == '\0') {
        print_str("Usage: write <filename> <text>\n");
        return;
    }

    // 1. Ищем, существует ли уже файл с таким именем (для перезаписи), или берем свободный слот
    int target = -1;
    for (int i = 0; i < MAX_FILES; i++) {
        if (fs_table.files[i].used && fs_strcmp(fs_table.files[i].name, filename)) {
            target = i;
            break;
        }
    }
    if (target == -1) {
        for (int i = 0; i < MAX_FILES; i++) {
            if (!fs_table.files[i].used) {
                target = i;
                break;
            }
        }
    }

    if (target == -1) {
        print_str("Error: Disk full (max 7 files)!\n");
        return;
    }

    // 2. Выделяем буфер на 512 байт в куче и копируем туда текст
    uint8_t* sector_buf = (uint8_t*)kmalloc(512);
    for (int i = 0; i < 512; i++) sector_buf[i] = 0;

    uint32_t len = fs_strlen(text);
    if (len > 511) len = 511;
    for (uint32_t i = 0; i < len; i++) {
        sector_buf[i] = text[i];
    }

    // 3. Пишем данные в сектор файла (101..107) и обновляем таблицу в секторе 100
    ata_write_sector(fs_table.files[target].sector, sector_buf);
    kfree(sector_buf);

    fs_strcpy(fs_table.files[target].name, filename, 32);
    fs_table.files[target].size = len;
    fs_table.files[target].used = 1;
    fs_sync();

    print_str("Saved '");
    print_str(filename);
    print_str("' (");
    print_uint(len);
    print_str(" bytes) to disk.\n");
}

void fs_cat(const char* filename) {
    if (filename[0] == '\0') {
        print_str("Usage: cat <filename>\n");
        return;
    }

    for (int i = 0; i < MAX_FILES; i++) {
        if (fs_table.files[i].used && fs_strcmp(fs_table.files[i].name, filename)) {
            uint8_t* sector_buf = (uint8_t*)kmalloc(512);
            ata_read_sector(fs_table.files[i].sector, sector_buf);
            sector_buf[511] = '\0';

            print_str((const char*)sector_buf);
            print_char('\n');
            kfree(sector_buf);
            return;
        }
    }

    print_str("File not found: ");
    print_str(filename);
    print_char('\n');
}

void fs_rm(const char* filename) {
    for (int i = 0; i < MAX_FILES; i++) {
        if (fs_table.files[i].used && fs_strcmp(fs_table.files[i].name, filename)) {
            fs_table.files[i].used = 0;
            fs_table.files[i].size = 0;
            fs_table.files[i].name[0] = '\0';
            fs_sync();
            print_str("Deleted: ");
            print_str(filename);
            print_char('\n');
            return;
        }
    }
    print_str("File not found: ");
    print_str(filename);
    print_char('\n');
}

void fs_exec(const char* filename) {
    if (filename[0] == '\0') {
        print_str("Usage: exec <filename>\n");
        return;
    }

    for (int i = 0; i < MAX_FILES; i++) {
        if (fs_table.files[i].used && fs_strcmp(fs_table.files[i].name, filename)) {
            // 1. Выделяем в куче исполняемую память под программу (512 байт)
            uint8_t* code_buf = (uint8_t*)kmalloc(512);
            if (!code_buf) {
                print_str("Error: Out of memory!\n");
                return;
            }

            // 2. Читаем машинные инструкции с диска прямо в выделенный буфер в ОЗУ!
            ata_read_sector(fs_table.files[i].sector, code_buf);

            print_str("Executing '");
            print_str(filename);
            print_str("' as background thread...\n");

            // 3. Превращаем указатель на байты в указатель на функцию и запускаем поток!
            __asm__ __volatile__("cli");
            //create_task(filename, (void (*)(void))code_buf, (uint32_t)code_buf);
            create_user_task(filename, (void (*)(void))code_buf, (uint32_t)code_buf);

            __asm__ __volatile__("sti");

            return;
        }
    }

    print_str("Executable not found: ");
    print_str(filename);
    print_char('\n');
}

