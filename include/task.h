#ifndef AEGIS_TASK_H
#define AEGIS_TASK_H

#include "types.h"

void task_init(void);
uint8_t task_create(task_entry_t entry, ring_level_t ring);
void task_yield(void);
task_control_block_t *task_get_current(void);
task_control_block_t *task_get(uint8_t id);
uint8_t task_kill(uint8_t id);
void task_tick(void);
uint32_t task_get_ticks(void);
void task_sleep(uint16_t ticks);
void task_check_sleepers(void);
uint8_t task_stack_watermark(uint8_t id);

#endif
