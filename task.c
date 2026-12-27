#include "task.h"
#include "heap.h"
#include "gdt_tss.h"

#define MAX_TASKS 8
#define STACK_SIZE 4096

#define TASK_UNUSED   0
#define TASK_RUNNING  1
#define TASK_ZOMBIE   2
#define TASK_SLEEPING 3

typedef struct {
    char     name[16];
    uint32_t esp;
    uint32_t stack_base;
    uint32_t code_base;   // Адрес буфера кода в куче (0 — если поток встроен в ядро)
    uint8_t  state;
    uint32_t wake_tick;
    uint32_t cpu_ticks;
    uint32_t kstack_base; // Стек ядра (нужен для TSS.esp0 при выходе из Ring 3)
} task_t;


static task_t tasks[MAX_TASKS];
static int current_task = 0;

extern volatile uint32_t timer_ticks;
extern void print_str(const char* str);
extern void print_uint(uint32_t num);
extern void print_char(char c);

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ __volatile__ ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static void copy_name(char* dst, const char* src) {
    int i = 0;
    while (src[i] != '\0' && i < 15) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void init_multitasking(void) {
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].state = TASK_UNUSED;
        tasks[i].esp = 0;
        tasks[i].stack_base = 0;
        tasks[i].code_base = 0;
        tasks[i].wake_tick = 0;
        tasks[i].cpu_ticks = 0;
    }
    copy_name(tasks[0].name, "kernel_shell");
    tasks[0].state = TASK_RUNNING;
    current_task = 0;
}

void create_task(const char* name, void (*entry_point)(void), uint32_t code_base) {
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            slot = i;
            break;
        }
    }
    if (slot == -1) {
        // Если слотов нет, сразу освобождаем память кода, чтобы не было утечки
        if (code_base != 0) kfree((void*)code_base);
        return;
    }

    uint32_t* stack_mem = (uint32_t*)kmalloc(STACK_SIZE);
    if (!stack_mem) {
        if (code_base != 0) kfree((void*)code_base);
        return;
    }

    uint32_t* esp = (uint32_t*)((uint8_t*)stack_mem + STACK_SIZE);

    *(--esp) = (uint32_t)task_exit;
    *(--esp) = 0x202;
    *(--esp) = 0x08;
    *(--esp) = (uint32_t)entry_point;

    for (int i = 0; i < 8; i++) *(--esp) = 0;

    copy_name(tasks[slot].name, name);
    tasks[slot].stack_base = (uint32_t)stack_mem;
    tasks[slot].code_base = code_base; // Сохраняем адрес кода для будущего kfree()
    tasks[slot].esp = (uint32_t)esp;
    tasks[slot].wake_tick = 0;
    tasks[slot].cpu_ticks = 0;
    tasks[slot].state = TASK_RUNNING;
}


void task_sleep(uint32_t ticks) {
    __asm__ __volatile__("cli");
    tasks[current_task].wake_tick = timer_ticks + ticks;
    tasks[current_task].state = TASK_SLEEPING;
    __asm__ __volatile__("sti");
    __asm__ __volatile__("int $32");
}

void task_exit(void) {
    __asm__ __volatile__("cli");
    tasks[current_task].state = TASK_ZOMBIE;
    __asm__ __volatile__("sti");
    __asm__ __volatile__("int $32");
    while (1) __asm__ __volatile__("hlt");
}

// Новая функция создания изолированного процесса в Ring 3!
void create_user_task(const char* name, void (*entry_point)(void), uint32_t code_base) {
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            slot = i;
            break;
        }
    }
    if (slot == -1) {
        if (code_base) kfree((void*)code_base);
        return;
    }

    // 1. Выделяем пользовательский стек (Ring 3) и стек ядра (Ring 0 для TSS)
    uint32_t* user_stack  = (uint32_t*)kmalloc(STACK_SIZE);
    uint32_t* kern_stack  = (uint32_t*)kmalloc(STACK_SIZE);
    if (!user_stack || !kern_stack) {
        if (user_stack) kfree(user_stack);
        if (kern_stack) kfree(kern_stack);
        if (code_base)  kfree((void*)code_base);
        return;
    }

    uint32_t user_esp = (uint32_t)user_stack + STACK_SIZE;
    uint32_t* esp     = (uint32_t*)((uint8_t*)kern_stack + STACK_SIZE);

    // 2. Формируем кадр возврата в RING 3 (5 значений для iretd!):
    *(--esp) = 0x23;                  // USER_SS (сегмент данных Ring 3: 0x20 | 3)
    *(--esp) = user_esp;              // USER_ESP (вершина пользовательского стека)
    *(--esp) = 0x202;                 // EFLAGS (IF = 1)
    *(--esp) = 0x1B;                  // USER_CS (сегмент кода Ring 3: 0x18 | 3)
    *(--esp) = (uint32_t)entry_point; // EIP (точка входа программы)

    // 3. 8 нулевых регистров для popad:
    for (int i = 0; i < 8; i++) *(--esp) = 0;

    copy_name(tasks[slot].name, name);
    tasks[slot].stack_base  = (uint32_t)user_stack;
    tasks[slot].kstack_base = (uint32_t)kern_stack;
    tasks[slot].code_base   = code_base;
    tasks[slot].esp         = (uint32_t)esp;
    tasks[slot].wake_tick   = 0;
    tasks[slot].cpu_ticks   = 0;
    tasks[slot].state       = TASK_RUNNING;
}

uint32_t schedule(uint32_t current_esp) {
    timer_ticks++;
    outb(0x20, 0x20);

    // Начисляем 1 тик процессорного времени тому потоку, который работал в этот момент!
    if (tasks[current_task].state == TASK_RUNNING) {
        tasks[current_task].cpu_ticks++;
    }

    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_SLEEPING && timer_ticks >= tasks[i].wake_tick) {
            tasks[i].state = TASK_RUNNING;
        }
    }

    if (tasks[current_task].state == TASK_RUNNING || tasks[current_task].state == TASK_SLEEPING) {
        tasks[current_task].esp = current_esp;
    }

    int next_task = current_task;
    for (int i = 0; i < MAX_TASKS; i++) {
        next_task = (next_task + 1) % MAX_TASKS;
        if (tasks[next_task].state == TASK_RUNNING) {
            break;
        }
    }

        // 4. Убираем зомби-потоки и освобождаем ВСЕ их ресурсы в куче
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_ZOMBIE && i != next_task) {
            kfree((void*)tasks[i].stack_base); // Освобождаем 4096 байт стека
            
            if (tasks[i].code_base != 0) {
                kfree((void*)tasks[i].code_base); // Освобождаем 512 байт кода программы!
                tasks[i].code_base = 0;
            }
            
            if (tasks[i].kstack_base) {
                kfree((void*)tasks[i].kstack_base);
                tasks[i].kstack_base = 0;
            }

            tasks[i].stack_base = 0;
            tasks[i].esp = 0;
            tasks[i].cpu_ticks = 0;
            tasks[i].state = TASK_UNUSED;
        }
    }


    current_task = next_task;

    // Если у потока есть отдельный стек ядра — прописываем его вершину в TSS!
    if (tasks[current_task].kstack_base != 0) {
        set_kernel_stack(tasks[current_task].kstack_base + STACK_SIZE);
    }

    return tasks[current_task].esp;

}

// --- Отрисовка таблицы процессов для команды top ---
void render_top_table(void) {
    print_str("=== MyOS Process Monitor (Press 'q' to quit) ===\n");
    print_str("Uptime: ");
    print_uint(timer_ticks / 100);
    print_str(" sec | Total Ticks: ");
    print_uint(timer_ticks);
    print_str("\n\n");

    print_str("PID   NAME             STATE      STACK_MEM   CPU_TICKS   CPU%\n");
    print_str("----------------------------------------------------------------\n");

    uint32_t total = (timer_ticks > 0) ? timer_ticks : 1;

    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) continue;

        // 1. PID
        print_uint(i);
        print_str("     ");

        // 2. NAME (выравниваем пробелами до 17 символов)
        print_str(tasks[i].name);
        int len = 0;
        while (tasks[i].name[len] != '\0') len++;
        for (int s = len; s < 17; s++) print_char(' ');

        // 3. STATE
        if (tasks[i].state == TASK_RUNNING)       print_str("RUNNING    ");
        else if (tasks[i].state == TASK_SLEEPING) print_str("SLEEPING   ");
        else if (tasks[i].state == TASK_ZOMBIE)   print_str("ZOMBIE     ");

        // 4. STACK_MEM
        if (i == 0) print_str("STATIC      ");
        else        print_str("4096 B      ");

        // 5. CPU_TICKS
        print_uint(tasks[i].cpu_ticks);
        print_str("          ");

        // 6. CPU% (доля тиков потока от общего числа тиков системы)
        uint32_t cpu_percent = (tasks[i].cpu_ticks * 100) / total;
        print_uint(cpu_percent);
        print_str("%\n");
    }
}


