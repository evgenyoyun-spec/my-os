#include <stdint.h>
#include "heap.h"
#include "task.h"
#include "spinlock.h"
#include "paging.h"
#include "ata.h"
#include "fs.h"

spinlock_t console_lock; // Глобальный спинлок для защиты видеопамяти и cursor_pos

extern void irq0_handler(void);
extern void irq1_handler(void);
extern void load_idt(void* idt_ptr);
extern void isr14_handler(void);
extern void syscall_handler(void);

struct idt_entry {
    uint16_t base_low;
    uint16_t sel;
    uint8_t  always0;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

struct idt_entry idt[256];
struct idt_ptr idtp;

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ __volatile__ ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ __volatile__ ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

const char scancode_to_ascii[] = {
    0,  27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0, ' '
};

volatile char* video_memory = (volatile char*)0xB8000;
int cursor_pos = 0;
const char COLOR = 0x2F;

char cmd_buffer[128];
int cmd_len = 0;

// Счетчик тиков таймера!
// Ключевое слово volatile обязательно: переменная меняется внутри прерывания,
// и компилятор не должен кэшировать ее значение в регистре.
volatile uint32_t timer_ticks = 0;

volatile uint8_t top_mode = 0;

// Таблица системных вызовов ядра по фиксированному физическому/виртуальному адресу 0x8000
typedef struct {
    void (*print_str)(const char* str);
    void (*task_sleep)(uint32_t ticks);
    void (*task_exit)(void);
} kernel_api_t;




// Проверка, начинается ли строка str с префикса prefix
int starts_with(const char* str, const char* prefix) {
    int i = 0;
    while (prefix[i] != '\0') {
        if (str[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

void update_hardware_cursor(void) {
    uint16_t pos = cursor_pos / 2;
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

void clear_screen(void) {
    for (int i = 0; i < 80 * 25 * 2; i += 2) {
        video_memory[i] = ' ';
        video_memory[i + 1] = COLOR;
    }
    cursor_pos = 0;
    update_hardware_cursor();
}

void print_char(char c) {
    if (c == '\n') {
        cursor_pos = ((cursor_pos / 160) + 1) * 160;
    } else if (c == '\b') {
        if (cursor_pos >= 2) {
            cursor_pos -= 2;
            video_memory[cursor_pos] = ' ';
            video_memory[cursor_pos + 1] = COLOR;
        }
    } else {
        video_memory[cursor_pos] = c;
        video_memory[cursor_pos + 1] = COLOR;
        cursor_pos += 2;
    }

    if (cursor_pos >= 80 * 25 * 2) {
        for (int i = 0; i < 80 * 24 * 2; i++) {
            video_memory[i] = video_memory[i + 160];
        }
        for (int i = 80 * 24 * 2; i < 80 * 25 * 2; i += 2) {
            video_memory[i] = ' ';
            video_memory[i + 1] = COLOR;
        }
        cursor_pos = 80 * 24 * 2;
    }
    update_hardware_cursor();
}

// Обновляем print_str: теперь она потокобезопасна!
void print_str(const char* str) {
    spinlock_acquire(&console_lock); // Захватываем экран целиком на время печати всей строки

    for (int i = 0; str[i] != '\0'; i++) {
        print_char(str[i]);
    }

    spinlock_release(&console_lock); // Освобождаем экран для других потоков
}

// void print_str(const char* str) {
//     for (int i = 0; str[i] != '\0'; i++) {
//         print_char(str[i]);
//     }
// }

// Наша функция вывода целого числа на экран (аналог %d в printf)
void print_uint(uint32_t num) {
    if (num == 0) {
        print_char('0');
        return;
    }
    char buf[16];
    int i = 0;
    while (num > 0) {
        buf[i++] = (num % 10) + '0'; // Берем последнюю цифру и переводим в ASCII
        num /= 10;
    }
    // Печатаем цифры в обратном порядке
    while (i > 0) {
        print_char(buf[--i]);
    }
}

int str_equal(const char* s1, const char* s2) {
    int i = 0;
    while (s1[i] != '\0' && s2[i] != '\0') {
        if (s1[i] != s2[i]) return 0;
        i++;
    }
    return s1[i] == s2[i];
}

void reboot_pc(void) {
    print_str("Rebooting system...\n");
    uint8_t good = 0x02;
    while (good & 0x02) {
        good = inb(0x64);
    }
    outb(0x64, 0xFE);
    __asm__ __volatile__("hlt");
}


// Фоновый поток №1: вращает спиннер в правом верхнем углу экрана
void spinner_task(void) {
    const char frames[] = {'|', '/', '-', '\\'};
    int idx = 0;
    while (1) {
        video_memory[158] = frames[idx];
        video_memory[159] = 0x2E;
        idx = (idx + 1) % 4;

        task_sleep(15); // Спим 15 тиков = 150 миллисекунд (0% нагрузки на ЦП!)
    }
}

// Фоновый поток №2: мигает индикатором сердцебиения [CPU] рядом со спиннером
void heartbeat_task(void) {
    int state = 0;
    while (1) {
        const char* label = state ? "[CPU*]" : "[CPU ]";
        for (int i = 0; i < 6; i++) {
            video_memory[(72 + i) * 2] = label[i];
            video_memory[(72 + i) * 2 + 1] = 0x2A;
        }
        state = !state;

        task_sleep(50); // Спим 50 тиков = 500 миллисекунд (ровно полсекунды!)
    }
}


void chatty_task_1(void) {
    for (int i = 0; i < 5; i++) {
        print_str("[Thread 1] AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n");
        for (volatile int d = 0; d < 2000000; d++);
    }
    print_str("[Thread 1] Done! Exiting...\n");
    // Здесь компилятор выполнит 'ret', возьмет адрес task_exit со дна стека и прыгнет туда!
}

void chatty_task_2(void) {
    for (int i = 0; i < 5; i++) {
        print_str("[Thread 2] BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB\n");
        for (volatile int d = 0; d < 2000000; d++);
    }
    print_str("[Thread 2] Done! Exiting...\n");
}

// 16-битная запись в порт ввода-вывода (нужна для управления питанием ACPI)
static inline void outw(uint16_t port, uint16_t val) {
    __asm__ __volatile__ ("outw %0, %1" : : "a"(val), "Nd"(port));
}

void shutdown_pc(void) {
    print_str("Shutting down system via ACPI...\n");

    // 1. Отправляем команду ACPI S5 (Soft Off) на порт чипсета QEMU (PIIX4)
    outw(0x604, 0x2000);

    // 2. Резервный порт для совместимости со старыми версиями QEMU / Bochs
    outw(0xB004, 0x2000);

    // 3. Если запущено на реальном железе без поддержки этих портов —
    // запрещаем прерывания и навсегда останавливаем процессор
    print_str("ACPI shutdown failed (real hardware?). CPU Halted.\n");
    __asm__ __volatile__("cli; hlt");
    while (1);
}


void execute_command(void) {
    cmd_buffer[cmd_len] = '\0';
    print_char('\n');

    if (cmd_len == 0) {
        // Пустая строка
    } else if (starts_with(cmd_buffer, "exec ")) {
        fs_exec(&cmd_buffer[5]);
    } else if (str_equal(cmd_buffer, "ls")) {
        fs_ls();
    } else if (str_equal(cmd_buffer, "format")) {
        fs_format();

    } else if (starts_with(cmd_buffer, "write ")) {
        // Парсим: "write <filename> <text>"
        char filename[32];
        int i = 6; // Пропускаем "write "
        int j = 0;
        while (cmd_buffer[i] != ' ' && cmd_buffer[i] != '\0' && j < 31) {
            filename[j++] = cmd_buffer[i++];
        }
        filename[j] = '\0';

        // Пропускаем пробел перед текстом файла
        const char* text = (cmd_buffer[i] == ' ') ? &cmd_buffer[i + 1] : "";
        fs_write(filename, text);

    } else if (starts_with(cmd_buffer, "cat ")) {
        fs_cat(&cmd_buffer[4]); // Передаем имя файла сразу после "cat "

    } else if (starts_with(cmd_buffer, "rm ")) {
        fs_rm(&cmd_buffer[3]);  // Передаем имя файла сразу после "rm "
    } else if (str_equal(cmd_buffer, "diskwrite")) {
        uint8_t* buf = (uint8_t*)kmalloc(512);
        for (int i = 0; i < 512; i++) buf[i] = 0;

        const char* secret = "Saved directly to Hard Disk LBA 100 by MyOS ATA Driver!";
        for (int i = 0; secret[i] != '\0'; i++) {
            buf[i] = secret[i];
        }

        ata_write_sector(100, buf);
        kfree(buf);
        print_str("Successfully wrote 512 bytes to Sector #100!\n");

    } else if (str_equal(cmd_buffer, "diskread")) {
        uint8_t* buf = (uint8_t*)kmalloc(512);
        ata_read_sector(100, buf);

        buf[511] = '\0'; // Гарантируем конец строки на случай если сектор пустой
        print_str("Read from Sector #100: ");
        if (buf[0] == 0) {
            print_str("<EMPTY SECTOR (zeros)>");
        } else {
            print_str((const char*)buf);
        }
        print_char('\n');
        kfree(buf);
    } else if (str_equal(cmd_buffer, "shutdown") || str_equal(cmd_buffer, "poweroff")) {
        shutdown_pc();
    } else if (str_equal(cmd_buffer, "top")) {
        clear_screen(); // Очищаем экран ОДИН раз при входе в top
        top_mode = 1;
        while (top_mode) {
            clear_screen();
            render_top_table();
            task_sleep(150); // Обновляем таблицу раз в 1500 мс (0% нагрузки на ЦП!)
        }
        clear_screen();
    } else if (str_equal(cmd_buffer, "faulttest")) {
        print_str("Attempting illegal write to unmapped virtual address 0x05000000...\n");
        volatile uint32_t* bad_ptr = (volatile uint32_t*)0x05000000;
        *bad_ptr = 0x12345678; // Здесь блок MMU процессора мгновенно заблокирует запись и вызовет INT 14!
    } else if (str_equal(cmd_buffer, "memtest")) {
        print_str("--- Initial Heap ---\n");
        print_heap_stats();

        print_str("\nAllocating A (100 B) and B (250 B)...\n");
        char* a = (char*)kmalloc(100);
        char* b = (char*)kmalloc(250);
        a[0] = 'O'; a[1] = 'K'; a[2] = '\0';
        print_heap_stats();

        print_str("\nFreeing A (100 B)...\n");
        kfree(a);
        print_heap_stats();

        print_str("\nFreeing B (250 B) -> Coalescing back into 1 block:\n");
        kfree(b);
        print_heap_stats();
    } else if (str_equal(cmd_buffer, "racetest")) {
        __asm__ __volatile__("cli");
        
        create_task("chatty_task_2", chatty_task_1, 0);
        create_task("chatty_task_2", chatty_task_2, 0);

        __asm__ __volatile__("sti");
    } else if (str_equal(cmd_buffer, "spawn")) {
        // Запрещаем прерывания на микросекунду создания потоков, чтобы планировщик не влез в середину
        __asm__ __volatile__("cli");
        
        create_task("spinner", spinner_task, 0);
        create_task("heartbeat", heartbeat_task, 0);

        __asm__ __volatile__("sti");
        print_str("Spawned 2 background threads! Look at top-right corner.\n");
    }
    else if (str_equal(cmd_buffer, "help")) {
        print_str("Available commands:\n");
        print_str("  help   - show this message\n");
        print_str("  uptime - show system uptime\n");
        print_str("  clear  - clear the screen\n");
        print_str("  info   - hardware info\n");
        print_str("  reboot - hardware CPU reset\n");
        print_str("  memtest - test kmalloc/kfree heap\n");
        print_str("  spawn - multitasking test\n");
        print_str("  racetest - text output race test\n");
        print_str("  faulttest - Memory fault test\n");
        print_str("  top - Show running tasks\n");
        print_str("  shutdown - power off the machine\n");
        print_str("  diskwrite - Write to disk\n");
        print_str("  diskread - Read from disk\n");
        print_str("  write <filename> <text>\n");
        print_str("  ls - display files\n");
        print_str("  format - format disk with MyFS\n");
        print_str("  exec - execute an app\n");
        
    } else if (str_equal(cmd_buffer, "uptime")) {
        uint32_t ticks = timer_ticks;
        uint32_t seconds = ticks / 100;
        uint32_t hundredths = ticks % 100;

        print_str("Uptime: ");
        print_uint(seconds);
        print_char('.');
        if (hundredths < 10) print_char('0'); // Ведущий ноль для сотых долей
        print_uint(hundredths);
        print_str(" sec (");
        print_uint(ticks);
        print_str(" ticks)\n");
    } else if (str_equal(cmd_buffer, "clear")) {
        clear_screen();
    } else if (str_equal(cmd_buffer, "info")) {
        print_str("MyOS x86 32-bit | PIT Timer 100Hz | VGA 0xB8000\n");
    } else if (str_equal(cmd_buffer, "reboot")) {
        reboot_pc();
    } else {
        print_str("Unknown command: ");
        print_str(cmd_buffer);
        print_str(" (type 'help')\n");
    }

    cmd_len = 0;
    if (!top_mode) {
        print_str("MyOS> ");
    }
}



// --- Обработчик прерывания таймера (вызывается 100 раз в секунду) ---
// void timer_handler_main(void) {
//     timer_ticks++;
//     // Обязательно подтверждаем прерывание контроллеру PIC!
//     outb(0x20, 0x20);
// }

// --- Обработчик прерывания клавиатуры ---
void keyboard_handler_main(void) {
    uint8_t scancode = inb(0x60);

    if (!(scancode & 0x80)) {
        if (scancode < sizeof(scancode_to_ascii)) {
            char c = scancode_to_ascii[scancode]; // Сначала получаем символ 'c'

            // Если открыт монитор процессов top — реагируем только на 'q'
            if (top_mode) {
                if (c == 'q' || c == 'Q') {
                    top_mode = 0;
                    clear_screen();
                    print_str("MyOS> ");
                }
                outb(0x20, 0x20);
                return;
            }


            if (c == '\n') {
                execute_command();
            } else if (c == '\b') {
                if (cmd_len > 0) {
                    cmd_len--;
                    print_char('\b');
                }
            } else if (c != 0 && cmd_len < 126) {
                cmd_buffer[cmd_len++] = c;
                print_char(c);
            }
        }
    }

    outb(0x20, 0x20);
}


// Настройка чипа таймера PIT (Intel 8253/8254)
void init_timer(uint32_t freq) {
    // Базовая частота кварца PIT = 1193180 Гц
    uint32_t divisor = 1193180 / freq;

    // Отправляем командный байт 0x36 в порт 0x43:
    // Канал 0, режим 3 (меандр), запись младшего и старшего байта делителя
    outb(0x43, 0x36);

    // Отправляем делитель в порт данных канала 0 (0x40) побайтово
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
}

void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_low = (base & 0xFFFF);
    idt[num].base_high = (base >> 16) & 0xFFFF;
    idt[num].sel = sel;
    idt[num].always0 = 0;
    idt[num].flags = flags;
}

void syscall_dispatcher(uint32_t syscall_num, uint32_t arg1) {
    if (syscall_num == 1) {
        // Syscall #1: sys_print(const char* str)
        print_str((const char*)arg1);
    } else if (syscall_num == 2) {
        // Syscall #2: sys_sleep(uint32_t ticks)
        task_sleep(arg1);
    } else if (syscall_num == 3) {
        // Syscall #3: sys_exit()
        task_exit();
    }
}

void init_idt_and_pic(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);

    // Разрешаем IRQ0 (таймер, бит 0) и IRQ1 (клавиатура, бит 1)!
    // Бинарная маска: 11111100b = 0xFC (0 означает «разрешено»)
    outb(0x21, 0xFC);
    outb(0xA1, 0xFF);

    // Регистрируем таймер на вектор 32 (IRQ0) и клавиатуру на вектор 33 (IRQ1)
    idt_set_gate(32, (uint32_t)irq0_handler, 0x08, 0x8E);
    idt_set_gate(33, (uint32_t)irq1_handler, 0x08, 0x8E);
    idt_set_gate(14, (uint32_t)isr14_handler, 0x08, 0x8E);
    idt_set_gate(0x80, (uint32_t)syscall_handler, 0x08, 0xEE);



    idtp.limit = (sizeof(struct idt_entry) * 256) - 1;
    idtp.base = (uint32_t)&idt;
    load_idt(&idtp);
}

void init_kernel_api(void) {
    kernel_api_t* api = (kernel_api_t*)0x8000;
    api->print_str  = print_str;
    api->task_sleep = task_sleep;
    api->task_exit  = task_exit;
}



void main(void) {
    spinlock_init(&console_lock);

    clear_screen();
    print_str("Welcome to MyOS Shell! Type 'help' to see commands.\n\n");
    print_str("MyOS> ");
    
    init_gdt_and_tss();

    init_heap(0x100000, 1024 * 1024); // Куча 1 МБ начиная с 1-го мегабайта ОЗУ
    fs_init();
    init_multitasking();
    init_kernel_api();
    init_timer(100); // Запускаем таймер на 100 Гц (1 тик = 10 мс)
    init_idt_and_pic();
    

    while (1) {
        __asm__ __volatile__("hlt");
    }
}



