/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "msgqueue.h"
#include "scheduler.h"
#include "cortex_m3.h"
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

int mq_send(msgqueue_t *mq, const void *msg) {
    uint32_t key = irq_save();

    /* `while`, not `if`: another sender may refill the slot before we run */
    while (mq->count >= mq->capacity) {
        os_block_current(&mq->send_wait);
        irq_restore(key);
        trigger_pendsv();
        key = irq_save();
    }

    mem_copy(mq->buffer + mq->tail * mq->msg_size, msg, mq->msg_size);
    mq->tail = (mq->tail + 1) % mq->capacity;
    mq->count++;

    tcb_t *waiter = os_waitq_pop(&mq->recv_wait);
    if (waiter)
        os_wake(waiter);

    irq_restore(key);
    trigger_pendsv();
    return 0;
}

int mq_recv(msgqueue_t *mq, void *msg) {
    uint32_t key = irq_save();

    while (mq->count == 0) {
        os_block_current(&mq->recv_wait);
        irq_restore(key);
        trigger_pendsv();
        key = irq_save();
    }

    mem_copy(msg, mq->buffer + mq->head * mq->msg_size, mq->msg_size);
    mq->head = (mq->head + 1) % mq->capacity;
    mq->count--;

    tcb_t *waiter = os_waitq_pop(&mq->send_wait);
    if (waiter)
        os_wake(waiter);

    irq_restore(key);
    trigger_pendsv();
    return 0;
}
