/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "semaphore.h"
#include "scheduler.h"
#include "cortex_m3.h"
#include <stddef.h>

void sem_init(semaphore_t *s, int32_t initial_count) {
    s->count      = initial_count;
    s->wait_queue = NULL;
}

void sem_wait(semaphore_t *s) {
    uint32_t key = irq_save();

    if (s->count > 0) {
        s->count--;
        irq_restore(key);
        return;
    }

    /* Block; sem_post hands the unit to us directly (no count change). */
    os_block_current(&s->wait_queue);
    irq_restore(key);
    trigger_pendsv();
}

/* Safe to call from an ISR. */
void sem_post(semaphore_t *s) {
    uint32_t key = irq_save();

    tcb_t *waiter = os_waitq_pop(&s->wait_queue);
    if (waiter != NULL)
        os_wake(waiter);
    else
        s->count++;

    irq_restore(key);
    trigger_pendsv();
}
