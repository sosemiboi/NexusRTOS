/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef MUTEX_H
#define MUTEX_H

#include "task.h"

/* Recursive mutex with priority inheritance and a priority-ordered
 * wait queue.  Ownership is handed directly to the next waiter. */
typedef struct {
    tcb_t   *owner;
    uint16_t count;          /* recursion depth */
    tcb_t   *wait_queue;
} mutex_t;

void mutex_init(mutex_t *m);
void mutex_lock(mutex_t *m);
int  mutex_unlock(mutex_t *m);   /* -1 if the caller is not the owner */

#endif
