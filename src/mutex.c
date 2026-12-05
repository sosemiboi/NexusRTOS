/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "mutex.h"
#include "scheduler.h"
#include "cortex_m3.h"
#include "ktrace.h"
#include <stddef.h>

void mutex_init(mutex_t *m) {
    m->owner      = NULL;
    m->count      = 0;
    m->wait_queue = NULL;
}

void mutex_lock(mutex_t *m) {
    uint32_t key = irq_save();
    tcb_t *self = os_get_current_task();

    if (m->owner == NULL) {
        m->owner = self;
        m->count = 1;
        ktrace_log(EVT_MUTEX_LOCK, self->id, 0);
        irq_restore(key);
        return;
    }

    if (m->owner == self) {          /* recursive lock: no self-deadlock */
        m->count++;
        irq_restore(key);
        return;
    }

    /* Priority inheritance: boost the owner so it can finish and release */
    if (m->owner->priority < self->priority)
        os_task_set_priority(m->owner, self->priority);

    ktrace_log(EVT_MUTEX_BLOCK, self->id, m->owner->id);
    os_block_current(&m->wait_queue);
    irq_restore(key);
    trigger_pendsv();
    /* Resumed: mutex_unlock() handed ownership directly to us. */
}

int mutex_unlock(mutex_t *m) {
    uint32_t key = irq_save();
    tcb_t *self = os_get_current_task();

    if (m->owner != self) {
        irq_restore(key);
        return -1;
    }
    if (--m->count > 0) {
        irq_restore(key);
        return 0;
    }

    ktrace_log(EVT_MUTEX_UNLOCK, self->id, 0);

    /* Drop any inherited priority */
    os_task_set_priority(self, self->base_priority);

    tcb_t *waiter = os_waitq_pop(&m->wait_queue);
    if (waiter != NULL) {
        m->owner = waiter;
        m->count = 1;
        /* New owner inherits from the highest remaining waiter */
        if (m->wait_queue && m->wait_queue->priority > waiter->priority)
            waiter->priority = m->wait_queue->priority;
        os_wake(waiter);
        ktrace_log(EVT_MUTEX_LOCK, waiter->id, 0);
    } else {
        m->owner = NULL;
    }

    irq_restore(key);
    trigger_pendsv();
    return 0;
}
