/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef MUTEX_H
#define MUTEX_H

#include "task.h"

/* Recursive mutex with priority inheritance and a priority-ordered
 * wait queue.  Ownership is handed directly to the next waiter. */
typedef struct mutex {
    tcb_t        *owner;
    uint16_t      count;         /* recursion depth                       */
    tcb_t        *wait_queue;
    struct mutex *next_owned;    /* link in owner->owned                  */
} mutex_t;

void mutex_init(mutex_t *m);
void mutex_lock(mutex_t *m);
/* OS_OK, or OS_ERR_TIMEOUT if not acquired within `timeout` ticks. */
int  mutex_lock_timeout(mutex_t *m, uint32_t timeout);
int  mutex_unlock(mutex_t *m);   /* OS_ERR_NOT_OWNER if not the owner */

/* Kernel internals (IRQs masked). */
void     mutex_update_owner_priority(tcb_t *owner);
uint32_t mutex_release_all(tcb_t *t);   /* returns how many were held */

#endif
