#ifndef GDT_TSS_H
#define GDT_TSS_H

#include <stdint.h>

void init_gdt_and_tss(void);
void set_kernel_stack(uint32_t stack);

#endif


