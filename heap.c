#include "heap.h"

// Внешние функции вывода из kernel.c для отладки кучи
extern void print_str(const char* str);
extern void print_uint(uint32_t num);

// Заголовок каждого блока памяти в куче (12 байт)
typedef struct block_header {
    uint32_t size;              // Размер полезной области данных (без заголовка)
    uint8_t  is_free;           // 1 — свободен, 0 — занят
    struct block_header* next;  // Указатель на следующий блок в памяти
} __attribute__((packed)) block_header_t;

static block_header_t* heap_head = NULL;

// Выравнивание размера по границе 4 байт (для быстрой работы 32-битного ЦП)
static uint32_t align4(uint32_t size) {
    return (size + 3) & ~3;
}

void init_heap(uint32_t start_addr, uint32_t size) {
    heap_head = (block_header_t*)start_addr;
    heap_head->size = size - sizeof(block_header_t);
    heap_head->is_free = 1;
    heap_head->next = NULL;
}

void* kmalloc(size_t size) {
    if (size == 0) return NULL;
    uint32_t aligned_size = align4(size);

    block_header_t* current = heap_head;

    // Ищем первый подходящий свободный блок (алгоритм First-Fit)
    while (current != NULL) {
        if (current->is_free && current->size >= aligned_size) {
            // Если блок сильно больше запрошенного размера — разрезаем его на два!
            if (current->size > aligned_size + sizeof(block_header_t) + 4) {
                block_header_t* new_block = (block_header_t*)((uint8_t*)current + sizeof(block_header_t) + aligned_size);
                new_block->size = current->size - aligned_size - sizeof(block_header_t);
                new_block->is_free = 1;
                new_block->next = current->next;

                current->size = aligned_size;
                current->next = new_block;
            }

            current->is_free = 0;
            // Возвращаем адрес сразу ПОСЛЕ заголовка
            return (void*)((uint8_t*)current + sizeof(block_header_t));
        }
        current = current->next;
    }

    return NULL; // Память в куче закончилась (Out of Memory)
}

void kfree(void* ptr) {
    if (ptr == NULL) return;

    // Отступаем назад на размер заголовка, чтобы найти метаданные блока
    block_header_t* header = (block_header_t*)((uint8_t*)ptr - sizeof(block_header_t));
    header->is_free = 1;

    // Дефрагментация (Coalescing): склеиваем соседние свободные блоки в один большой
    block_header_t* current = heap_head;
    while (current != NULL && current->next != NULL) {
        if (current->is_free && current->next->is_free) {
            current->size += sizeof(block_header_t) + current->next->size;
            current->next = current->next->next;
            // Не сдвигаем current, чтобы проверить, не свободен ли следующий блок за ним
        } else {
            current = current->next;
        }
    }
}

// Утилита для просмотра карты блоков памяти прямо в консоли ОС
void print_heap_stats(void) {
    block_header_t* current = heap_head;
    int idx = 0;
    while (current != NULL) {
        print_str("Block #");
        print_uint(idx++);
        print_str(" | Addr: ");
        print_uint((uint32_t)current);
        print_str(" | Size: ");
        print_uint(current->size);
        print_str(" B | ");
        print_str(current->is_free ? "[FREE]\n" : "[USED]\n");
        current = current->next;
    }
}

