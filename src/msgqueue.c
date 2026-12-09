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

/*
 * One attempt each.  OS_OK on success; if the queue is full (empty) the
 * caller either gets OS_ERR_TIMEOUT (timeout == OS_NO_WAIT) or is put to
 * sleep for up to `timeout` ticks and gets OS_BLOCKED, after which it must
 * simply try again with whatever time is left: unlike a semaphore, a slot
 * is not reserved for the task that is woken.
 */
int mq_try_send(msgqueue_t *mq, const void *msg, uint32_t timeout) {
    uint32_t key = irq_save();

    if (mq->count >= mq->capacity) {
        if (timeout == OS_NO_WAIT) {
            irq_restore(key);
            return OS_ERR_TIMEOUT;
        }
        os_block_current_timeout(&mq->send_wait, timeout);
        irq_restore(key);
        trigger_pendsv();
        return OS_BLOCKED;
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

int mq_try_recv(msgqueue_t *mq, void *msg, uint32_t timeout) {
    uint32_t key = irq_save();

    if (mq->count == 0) {
        if (timeout == OS_NO_WAIT) {
            irq_restore(key);
            return OS_ERR_TIMEOUT;
        }
        os_block_current_timeout(&mq->recv_wait, timeout);
        irq_restore(key);
        trigger_pendsv();
        return OS_BLOCKED;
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

/* `for` loop, not one try: another task may take the slot before we run. */
int mq_send_timeout(msgqueue_t *mq, const void *msg, uint32_t timeout) {
    uint32_t start = os_get_ticks();
    for (;;) {
        int r = mq_try_send(mq, msg,
                            os_ticks_left(start, timeout, os_get_ticks()));
        if (r != OS_BLOCKED)
            return r;
    }
}

int mq_recv_timeout(msgqueue_t *mq, void *msg, uint32_t timeout) {
    uint32_t start = os_get_ticks();
    for (;;) {
        int r = mq_try_recv(mq, msg,
                            os_ticks_left(start, timeout, os_get_ticks()));
        if (r != OS_BLOCKED)
            return r;
    }
}

int mq_send(msgqueue_t *mq, const void *msg) {
    return mq_send_timeout(mq, msg, OS_WAIT_FOREVER);
}

int mq_recv(msgqueue_t *mq, void *msg) {
    return mq_recv_timeout(mq, msg, OS_WAIT_FOREVER);
}
