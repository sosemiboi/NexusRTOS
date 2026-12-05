/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "msgqueue.h"
#include "scheduler.h"
#include "cortex_m3.h"
#include "sysclock.h"
#include <stddef.h>

static void mem_copy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--)
        *d++ = *s++;
}

void mq_init(msgqueue_t *mq, void *buffer, uint32_t msg_size,
             uint32_t capacity) {
    mq->buffer    = (uint8_t *)buffer;
    mq->msg_size  = msg_size;
    mq->capacity  = capacity;
    mq->count     = 0;
    mq->head      = 0;
    mq->tail      = 0;
    mq->send_wait = NULL;
    mq->recv_wait = NULL;
}

/* Block on `q` for at most what is left of `timeout` (measured from
 * `start`).  Returns 0 if the caller should give up.  IRQs masked on entry
 * and on return; re-enabled while we sleep. */
static int wait_slot(tcb_t **q, uint32_t start, uint32_t timeout,
                     uint32_t *key) {
    uint32_t left = OS_WAIT_FOREVER;
    if (timeout != OS_WAIT_FOREVER) {
        uint32_t used = os_get_ticks() - start;
        if (used >= timeout)
            return 0;
        left = timeout - used;
    }
    os_block_current_timeout(q, left);
    irq_restore(*key);
    trigger_pendsv();
    *key = irq_save();
    return 1;
}

int mq_send_timeout(msgqueue_t *mq, const void *msg, uint32_t timeout) {
    uint32_t start = os_get_ticks();
    uint32_t key = irq_save();

    /* `while`, not `if`: another sender may refill the slot before we run */
    while (mq->count >= mq->capacity) {
        if (!wait_slot(&mq->send_wait, start, timeout, &key)) {
            irq_restore(key);
            return OS_ERR_TIMEOUT;
        }
    }

    mem_copy(mq->buffer + mq->tail * mq->msg_size, msg, mq->msg_size);
    mq->tail = (mq->tail + 1) % mq->capacity;
    mq->count++;

    tcb_t *waiter = os_waitq_pop(&mq->recv_wait);
    if (waiter)
        os_wake(waiter);

    irq_restore(key);
    trigger_pendsv();
    return OS_OK;
}

int mq_recv_timeout(msgqueue_t *mq, void *msg, uint32_t timeout) {
    uint32_t start = os_get_ticks();
    uint32_t key = irq_save();

    while (mq->count == 0) {
        if (!wait_slot(&mq->recv_wait, start, timeout, &key)) {
            irq_restore(key);
            return OS_ERR_TIMEOUT;
        }
    }

    mem_copy(msg, mq->buffer + mq->head * mq->msg_size, mq->msg_size);
    mq->head = (mq->head + 1) % mq->capacity;
    mq->count--;

    tcb_t *waiter = os_waitq_pop(&mq->send_wait);
    if (waiter)
        os_wake(waiter);

    irq_restore(key);
    trigger_pendsv();
    return OS_OK;
}

int mq_send(msgqueue_t *mq, const void *msg) {
    return mq_send_timeout(mq, msg, OS_WAIT_FOREVER);
}

int mq_recv(msgqueue_t *mq, void *msg) {
    return mq_recv_timeout(mq, msg, OS_WAIT_FOREVER);
}
