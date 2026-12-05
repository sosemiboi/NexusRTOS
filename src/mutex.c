/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * Recursive mutex with priority inheritance, direct handoff and optional
 * timeout.  Every task keeps a list of the mutexes it owns, so the kernel
 * can (a) compute the right inherited priority when a waiter leaves and
 * (b) release them if the owner crashes or is deleted.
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
    m->next_owned = NULL;
}

/* ---- Ownership bookkeeping (IRQs masked) --------------------------- */

static void take(mutex_t *m, tcb_t *t) {
    m->owner      = t;
    m->count      = 1;
    m->next_owned = t->owned;
    t->owned      = m;
    ktrace_log(EVT_MUTEX_LOCK, t->id, 0);
}

static void unlink_owned(mutex_t *m, tcb_t *t) {
    mutex_t **pp = &t->owned;
    while (*pp != NULL && *pp != m)
        pp = &(*pp)->next_owned;
    if (*pp == m)
        *pp = m->next_owned;
    m->next_owned = NULL;
}

/* Effective priority = max(base, highest waiter on any mutex it owns). */
void mutex_update_owner_priority(tcb_t *owner) {
    uint8_t prio = owner->base_priority;
    for (mutex_t *m = owner->owned; m != NULL; m = m->next_owned)
        if (m->wait_queue && m->wait_queue->priority > prio)
            prio = m->wait_queue->priority;   /* queue is priority-ordered */
    os_task_set_priority(owner, prio);
}

/* Give `m` to its highest-priority waiter, or leave it free. */
static void hand_off(mutex_t *m) {
    tcb_t *waiter = os_waitq_pop(&m->wait_queue);
    if (waiter == NULL) {
        m->owner = NULL;
        m->count = 0;
        return;
    }
    waiter->wait_mutex = NULL;
    take(m, waiter);
    mutex_update_owner_priority(waiter);  /* inherit from remaining waiters */
    os_wake(waiter);
}

uint32_t mutex_release_all(tcb_t *t) {
    uint32_t n = 0;
    while (t->owned != NULL) {
        mutex_t *m = t->owned;
        t->owned = m->next_owned;
        m->next_owned = NULL;
        ktrace_log(EVT_MUTEX_RELEASE, t->id, m->wait_queue ? m->wait_queue->id : 0xFF);
        hand_off(m);
        n++;
    }
    t->priority = t->base_priority;
    return n;
}

/* ---- Public API ---------------------------------------------------- */

int mutex_acquire(mutex_t *m, uint32_t timeout) {
    uint32_t key = irq_save();
    tcb_t *self = os_get_current_task();

    if (m->owner == NULL) {
        take(m, self);
        irq_restore(key);
        return OS_OK;
    }
    if (m->owner == self) {          /* recursive lock: no self-deadlock */
        m->count++;
        irq_restore(key);
        return OS_OK;
    }
    if (timeout == OS_NO_WAIT) {
        irq_restore(key);
        return OS_ERR_TIMEOUT;
    }

    /* Priority inheritance: boost the owner so it can finish and release */
    if (m->owner->priority < self->priority)
        os_task_set_priority(m->owner, self->priority);

    ktrace_log(EVT_MUTEX_BLOCK, self->id, m->owner->id);
    self->wait_mutex = m;
    os_block_current_timeout(&m->wait_queue, timeout);
    irq_restore(key);
    trigger_pendsv();
    return OS_BLOCKED;
}

int mutex_lock_timeout(mutex_t *m, uint32_t timeout) {
    int r = mutex_acquire(m, timeout);
    /* Woken: either unlock handed ownership to us, or the timeout fired
     * (os_wait_expired removed us and dropped the owner's boost). */
    if (r == OS_BLOCKED)
        r = os_get_current_task()->timed_out ? OS_ERR_TIMEOUT : OS_OK;
    return r;
}

void mutex_lock(mutex_t *m) {
    (void)mutex_lock_timeout(m, OS_WAIT_FOREVER);
}

int mutex_unlock(mutex_t *m) {
    uint32_t key = irq_save();
    tcb_t *self = os_get_current_task();

    if (m->owner != self) {
        irq_restore(key);
        return OS_ERR_NOT_OWNER;
    }
    if (--m->count > 0) {
        irq_restore(key);
        return OS_OK;
    }

    ktrace_log(EVT_MUTEX_UNLOCK, self->id, 0);
    unlink_owned(m, self);
    hand_off(m);
    /* Drop the boost this mutex gave us, keep any from others we hold */
    mutex_update_owner_priority(self);

    irq_restore(key);
    trigger_pendsv();
    return OS_OK;
}
