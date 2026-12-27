#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

void init_paging(void);
void page_fault_handler(uint32_t err_code, uint32_t fault_addr);

#endif

