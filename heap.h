#ifndef HEAP_H
#define HEAP_H

#include <stdint.h>
#include <stddef.h>

void init_heap(uint32_t start_addr, uint32_t size);
void* kmalloc(size_t size);
void kfree(void* ptr);
void print_heap_stats(void);

#endif

