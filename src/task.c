#include "../include/aegis.h"

#include <avr/interrupt.h>
#include <avr/io.h>
#include <avr/wdt.h>

#include <string.h>

static task_control_block_t tasks[AEGIS_MAX_TASKS];
static volatile uint8_t current_task = 0;
static uint8_t task_count = 0;
static volatile uint32_t tick_count = 0;
uint16_t ctx_switch_sp;

extern system_state_t g_system_state;

#define SAVE_CONTEXT()                                      \
    __asm__ __volatile__ (                                          \
        "push r0                            \n\t"           \
        "in   r0, __SREG__                  \n\t"           \
        "cli                                \n\t"           \
        "push r0                            \n\t"           \
        "push r1                            \n\t"           \
        "clr  r1                            \n\t"           \
        "push r2                            \n\t"           \
        "push r3                            \n\t"           \
        "push r4                            \n\t"           \
        "push r5                            \n\t"           \
        "push r6                            \n\t"           \
        "push r7                            \n\t"           \
        "push r8                            \n\t"           \
        "push r9                            \n\t"           \
        "push r10                           \n\t"           \
        "push r11                           \n\t"           \
        "push r12                           \n\t"           \
        "push r13                           \n\t"           \
        "push r14                           \n\t"           \
        "push r15                           \n\t"           \
        "push r16                           \n\t"           \
        "push r17                           \n\t"           \
        "push r18                           \n\t"           \
        "push r19                           \n\t"           \
        "push r20                           \n\t"           \
        "push r21                           \n\t"           \
        "push r22                           \n\t"           \
        "push r23                           \n\t"           \
        "push r24                           \n\t"           \
        "push r25                           \n\t"           \
        "push r26                           \n\t"           \
        "push r27                           \n\t"           \
        "push r28                           \n\t"           \
        "push r29                           \n\t"           \
        "push r30                           \n\t"           \
        "push r31                           \n\t"           \
    )

#define RESTORE_CONTEXT()                                   \
    __asm__ __volatile__ (                                          \
        "pop  r31                           \n\t"           \
        "pop  r30                           \n\t"           \
        "pop  r29                           \n\t"           \
        "pop  r28                           \n\t"           \
        "pop  r27                           \n\t"           \
        "pop  r26                           \n\t"           \
        "pop  r25                           \n\t"           \
        "pop  r24                           \n\t"           \
        "pop  r23                           \n\t"           \
        "pop  r22                           \n\t"           \
        "pop  r21                           \n\t"           \
        "pop  r20                           \n\t"           \
        "pop  r19                           \n\t"           \
        "pop  r18                           \n\t"           \
        "pop  r17                           \n\t"           \
        "pop  r16                           \n\t"           \
        "pop  r15                           \n\t"           \
        "pop  r14                           \n\t"           \
        "pop  r13                           \n\t"           \
        "pop  r12                           \n\t"           \
        "pop  r11                           \n\t"           \
        "pop  r10                           \n\t"           \
        "pop  r9                            \n\t"           \
        "pop  r8                            \n\t"           \
        "pop  r7                            \n\t"           \
        "pop  r6                            \n\t"           \
        "pop  r5                            \n\t"           \
        "pop  r4                            \n\t"           \
        "pop  r3                            \n\t"           \
        "pop  r2                            \n\t"           \
        "pop  r1                            \n\t"           \
        "pop  r0                            \n\t"           \
        "out  __SREG__, r0                  \n\t"           \
        "pop  r0                            \n\t"           \
    )

void task_init(void)
{
    memset(tasks, 0, sizeof(tasks));

    tasks[0].id    = 0;
    tasks[0].ring  = RING_KERNEL;
    tasks[0].state = TASK_RUNNING;
    tasks[0].sp    = 0;
    tasks[0].wake_tick = 0;
    current_task   = 0;
    task_count     = 1;

    tick_count = 0;
}

uint8_t task_create(task_entry_t entry, ring_level_t ring)
{
    if (ring >= AEGIS_RING_COUNT)
        return 0xFF;

    ring_descriptor_t *ring_desc = ring_get_descriptor(ring);
    if (!ring_desc)
        return 0xFF;

    uint8_t id = 0xFF;
    for (uint8_t i = 1; i < AEGIS_MAX_TASKS; i++) {
        if (tasks[i].state == TASK_DEAD || (i >= task_count)) {
            id = i;
            break;
        }
    }
    if (id == 0xFF)
        return 0xFF;

    task_control_block_t *tcb = &tasks[id];

    uint16_t entry_addr = (uint16_t)entry;
    uint8_t *sp = (uint8_t *)(uint16_t)ring_desc->stack_base;

    *(sp--) = (uint8_t)(entry_addr & 0xFF);
    *(sp--) = (uint8_t)((entry_addr >> 8) & 0xFF);

    *(sp--) = 0x00;

    *(sp--) = 0x80;

    for (uint8_t i = 0; i < 31; i++)
        *(sp--) = 0x00;

    tcb->sp    = (uint16_t)sp;
    tcb->ring  = ring;
    tcb->state = TASK_READY;
    tcb->id    = id;
    tcb->wake_tick = 0;

    if (id >= task_count)
        task_count = id + 1;
    return id;
}

static void task_switch_context(void)
{
    wdt_reset();
    tasks[current_task].sp = ctx_switch_sp;
    if (tasks[current_task].state != TASK_DEAD &&
        tasks[current_task].state != TASK_SLEEPING)
        tasks[current_task].state = TASK_READY;

    if (ring_check_canary(tasks[current_task].ring)) {
        exc_raise(EXCEPTION_CANARY_CORRUPT,
                  tasks[current_task].ring, 0, current_task);
    }

    uint8_t next = current_task;
    for (uint8_t i = 0; i < task_count; i++) {
        next = (next + 1) % task_count;
        if (tasks[next].state == TASK_READY)
            break;
    }

    if (tasks[next].state != TASK_READY)
        next = current_task;

    current_task = next;
    tasks[current_task].state = TASK_RUNNING;

    if (ring_check_canary(tasks[current_task].ring)) {
        exc_raise(EXCEPTION_CANARY_CORRUPT,
                  tasks[current_task].ring, 0, current_task);
    }

    g_system_state.current_ring = tasks[current_task].ring;

    ctx_switch_sp = tasks[current_task].sp;
}

static void task_timer_and_switch(void)
{
    wdt_reset();
    tick_count++;

    uint16_t now = (uint16_t)(tick_count & 0xFFFF);
    for (uint8_t i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_SLEEPING) {
            int16_t diff = (int16_t)(now - tasks[i].wake_tick);
            if (diff >= 0)
                tasks[i].state = TASK_READY;
        }
    }

    tasks[current_task].sp = ctx_switch_sp;
    if (tasks[current_task].state != TASK_DEAD &&
        tasks[current_task].state != TASK_SLEEPING)
        tasks[current_task].state = TASK_READY;

    uint8_t next = current_task;
    for (uint8_t i = 0; i < task_count; i++) {
        next = (next + 1) % task_count;
        if (tasks[next].state == TASK_READY)
            break;
    }

    if (tasks[next].state != TASK_READY)
        next = current_task;

    current_task = next;
    tasks[current_task].state = TASK_RUNNING;
    g_system_state.current_ring = tasks[current_task].ring;
    ctx_switch_sp = tasks[current_task].sp;
}

void __attribute__((naked)) task_yield(void)
{
    SAVE_CONTEXT();
    __asm__ __volatile__ (
        "in   r24, __SP_L__           \n\t"
        "in   r25, __SP_H__           \n\t"
        "sts  ctx_switch_sp, r24      \n\t"
        "sts  ctx_switch_sp+1, r25    \n\t"
    );
    task_switch_context();
    __asm__ __volatile__ (
        "lds  r24, ctx_switch_sp      \n\t"
        "lds  r25, ctx_switch_sp+1    \n\t"
        "out  __SP_H__, r25           \n\t"
        "out  __SP_L__, r24           \n\t"
    );
    RESTORE_CONTEXT();
    __asm__ __volatile__ ("ret");
}

/* task_preempt_isr removed logic inlined into TIMER0_COMPA_vect below */

task_control_block_t *task_get_current(void)
{
    if (task_count == 0)
        return (task_control_block_t *)0;
    return &tasks[current_task];
}

task_control_block_t *task_get(uint8_t id)
{
    if (id >= AEGIS_MAX_TASKS)
        return (task_control_block_t *)0;
    return &tasks[id];
}

uint8_t task_kill(uint8_t id)
{
    if (id >= AEGIS_MAX_TASKS || id == 0)
        return 1;
    if (tasks[id].state == TASK_DEAD)
        return 1;
    tasks[id].state = TASK_DEAD;
    return 0;
}

void task_tick(void)
{
    tick_count++;
}

uint32_t task_get_ticks(void)
{
    uint8_t sreg = SREG;
    cli();
    uint32_t t = tick_count;
    SREG = sreg;
    return t;
}

void task_sleep(uint16_t ticks)
{
    uint8_t sreg = SREG;
    cli();
    tasks[current_task].wake_tick = (uint16_t)(tick_count & 0xFFFF) + ticks;
    tasks[current_task].state = TASK_SLEEPING;
    SREG = sreg;
    task_yield();
}

void task_check_sleepers(void)
{
    uint16_t now = (uint16_t)(tick_count & 0xFFFF);
    for (uint8_t i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_SLEEPING) {
            int16_t diff = (int16_t)(now - tasks[i].wake_tick);
            if (diff >= 0)
                tasks[i].state = TASK_READY;
        }
    }
}

uint8_t task_stack_watermark(uint8_t id)
{
    if (id >= task_count)
        return 0;

    ring_descriptor_t *desc = ring_get_descriptor(tasks[id].ring);
    if (!desc)
        return 0;

    uint8_t used = 0;
    volatile uint8_t *p = (volatile uint8_t *)desc->stack_top;
    for (uint8_t i = 0; i < desc->stack_size; i++) {
        if (p[i] != 0x00 && p[i] != AEGIS_CANARY_VALUE) {
            used = desc->stack_size - i;
            break;
        }
    }
    return used;
}

ISR(TIMER0_COMPA_vect, ISR_NAKED)
{
    SAVE_CONTEXT();
    __asm__ __volatile__ (
        "in   r24, __SP_L__           \n\t"
        "in   r25, __SP_H__           \n\t"
        "sts  ctx_switch_sp, r24      \n\t"
        "sts  ctx_switch_sp+1, r25    \n\t"
    );
    task_timer_and_switch();
    __asm__ __volatile__ (
        "lds  r24, ctx_switch_sp      \n\t"
        "lds  r25, ctx_switch_sp+1    \n\t"
        "out  __SP_H__, r25           \n\t"
        "out  __SP_L__, r24           \n\t"
    );
    RESTORE_CONTEXT();
    __asm__ __volatile__ ("reti");
}
