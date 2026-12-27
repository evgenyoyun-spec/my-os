#ifndef TASK_H
#define TASK_H

#include <stdint.h>

void init_multitasking(void);
void create_task(const char* name, void (*entry_point)(void), uint32_t code_base);
void create_user_task(const char* name, void (*entry_point)(void), uint32_t code_base);
void task_exit(void);
void task_sleep(uint32_t ticks);
uint32_t schedule(uint32_t current_esp);
void render_top_table(void);

#endif

