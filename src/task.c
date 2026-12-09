/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "task.h"
#include "scheduler.h"
#include "cortex_m3.h"
#include "ktrace.h"
#include "syscall.h"
#include <stddef.h>

/* context_switch.s hard-codes these offsets. */
_Static_assert(offsetof(tcb_t, stack_ptr)     == 0, "PendSV: stack_ptr @0");
_Static_assert(offsetof(tcb_t, stack_limit)   == 4, "PendSV: stack_limit @4");
_Static_assert(offsetof(tcb_t, fault_pending) == 8, "PendSV: fault_pending @8");
_Static_assert(offsetof(tcb_t, unpriv)        == 9, "PendSV: unpriv @9");

/*
 * Stacks live outside the TCBs, so an overflow can no longer run into
 * kernel scheduling state, and each one is 2 KB aligned so it can later be
 * covered by a single MPU region (only 32-byte alignment is needed for the
 * guard used today).
 */
static uint32_t task_stacks[MAX_TASKS][STACK_SIZE]
    __attribute__((aligned(STACK_SIZE * 4)));

static void task_return_handler(void) {
    tcb_t *self = os_get_current_task();
    if (self)
        os_task_delete(self->id);
    while (1)
        ;
}

/* Paint the stack and build the initial exception frame.  Also used by the
 * fault manager to restart a task from its entry point. */
void os_task_reset_stack(tcb_t *t) {
    uint32_t *base = t->stack_base;

    for (int i = STACK_GUARD_WORDS;
         i < STACK_GUARD_WORDS + STACK_CANARY_WORDS; i++)
        base[i] = STACK_CANARY;
    for (int i = STACK_GUARD_WORDS + STACK_CANARY_WORDS; i < STACK_SIZE; i++)
        base[i] = STACK_FILL;

    uint32_t *sp = &base[STACK_SIZE];

    /* Hardware-saved exception frame (high addr -> low addr) */
    *(--sp) = 0x01000000u;                          /* xPSR: Thumb bit   */
    *(--sp) = (uint32_t)t->entry_func & ~1u;        /* PC (bit0 clear)   */
    /* LR: where the task goes if its function returns.  A user task
     * cannot call kernel code directly, so it exits via SYS_EXIT. */
    *(--sp) = t->unpriv ? (uint32_t)sys_exit
                        : (uint32_t)task_return_handler;
    *(--sp) = 0;                                    /* R12               */
    *(--sp) = 0;                                    /* R3                */
    *(--sp) = 0;                                    /* R2                */
    *(--sp) = 0;                                    /* R1                */
    *(--sp) = (uint32_t)t->entry_arg;               /* R0                */

    /* Software-saved R4-R11 */
    for (int i = 0; i < 8; i++)
        *(--sp) = 0;

    t->stack_ptr   = sp;
    t->stack_limit = &base[STACK_GUARD_WORDS];
}

/* High-water mark: how much of the usable stack has ever been touched. */
uint32_t os_task_stack_used_pct(const tcb_t *t) {
    const uint32_t first  = STACK_GUARD_WORDS + STACK_CANARY_WORDS;
    const uint32_t usable = STACK_SIZE - first;
    uint32_t untouched = 0;
    for (uint32_t i = first; i < STACK_SIZE; i++) {
        if (t->stack_base[i] != STACK_FILL)
            break;
        untouched++;
    }
    return ((usable - untouched) * 100u) / usable;
}

static void str_copy(char *dst, const char *src, int max) {
    int i = 0;
    while (i < max - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* ---- Public API ---------------------------------------------------- */

static int task_create(task_func_t func, void *arg, uint8_t priority,
                       const char *name, uint8_t unpriv) {
    if (priority >= MAX_PRIORITY_LEVELS || func == NULL)
        return -1;

    uint32_t key = irq_save();

    int slot = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_pool[i].state == TASK_TERMINATED &&
            &task_pool[i] != current_task) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        irq_restore(key);
        return -1;
    }

    tcb_t *tcb = &task_pool[slot];
    tcb->id             = (uint8_t)slot;
    tcb->priority       = priority;
    tcb->base_priority  = priority;
    tcb->delay_ticks    = 0;
    tcb->next           = NULL;
    tcb->wait_q         = NULL;
    tcb->wait_mutex     = NULL;
    tcb->owned          = NULL;
    tcb->timed_out      = 0;
    tcb->entry_func     = func;
    tcb->entry_arg      = arg;
    tcb->restartable    = 0;
    tcb->unpriv         = unpriv;
    tcb->prio_peak      = priority;
    tcb->fault_pending  = 0;
    tcb->run_us         = 0;
    tcb->last_in_us     = 0;
    tcb->switch_count   = 0;
    tcb->fault_count    = 0;
    tcb->stack_base     = task_stacks[slot];
    str_copy(tcb->name, name ? name : "?", sizeof(tcb->name));
    os_task_reset_stack(tcb);

    tcb->state = TASK_READY;
    os_ready_queue_add(tcb);
    os_task_count_inc();
    ktrace_log(EVT_TASK_CREATE, (uint8_t)slot, priority);

    irq_restore(key);
    if (current_task != NULL)  /* scheduler running: new task may out-rank us */
        trigger_pendsv();
    return slot;
}

void os_task_delay(uint32_t ticks) {
    if (ticks == 0) {          /* delay(0) used to block forever */
        os_task_yield();
        return;
    }
    uint32_t key = irq_save();
    tcb_t *self       = os_get_current_task();
    self->delay_ticks = ticks;
    self->state       = TASK_BLOCKED;
    ktrace_log(EVT_TASK_DELAY, self->id, (uint16_t)(ticks & 0xFFFF));
    irq_restore(key);

    trigger_pendsv();
}

void os_task_yield(void) {
    trigger_pendsv();
}

void os_task_delete(uint8_t task_id) {
    if (task_id >= MAX_TASKS)
        return;

    uint32_t key = irq_save();
    tcb_t *tcb = &task_pool[task_id];
    if (tcb->state == TASK_TERMINATED) {
        irq_restore(key);
        return;
    }
    os_task_detach(tcb);         /* also frees any mutexes it still holds */
    tcb->state = TASK_TERMINATED;
    os_task_count_dec();
    ktrace_log(EVT_TASK_DELETE, task_id, 0);
    irq_restore(key);

    if (tcb == os_get_current_task())
        trigger_pendsv();
}

int os_task_create(task_func_t func, void *arg, uint8_t priority,
                   const char *name) {
    return task_create(func, arg, priority, name, 0);
}

int os_task_create_user(task_func_t func, void *arg, uint8_t priority,
                        const char *name) {
    return task_create(func, arg, priority, name, 1);
}

tcb_t *os_task_get(uint8_t id) {
    if (id >= MAX_TASKS)
        return NULL;
    return &task_pool[id];
}
