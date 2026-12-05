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

int sem_wait_timeout(semaphore_t *s, uint32_t timeout) {
    uint32_t key = irq_save();

    if (s->count > 0) {
        s->count--;
        irq_restore(key);
        return OS_OK;
    }
    if (timeout == OS_NO_WAIT) {
        irq_restore(key);
        return OS_ERR_TIMEOUT;
    }

    /* Block; sem_post hands the unit to us directly (no count change),
     * or SysTick takes us off the queue when the timeout expires. */
    tcb_t *self = os_get_current_task();
    os_block_current_timeout(&s->wait_queue, timeout);
    irq_restore(key);
    trigger_pendsv();
    return self->timed_out ? OS_ERR_TIMEOUT : OS_OK;
}

void sem_wait(semaphore_t *s) {
    (void)sem_wait_timeout(s, OS_WAIT_FOREVER);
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
