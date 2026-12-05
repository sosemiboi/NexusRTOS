/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef SEMAPHORE_H
#define SEMAPHORE_H

#include <stdint.h>
#include "task.h"

typedef struct semaphore {
    volatile int32_t count;
    tcb_t *wait_queue;
} semaphore_t;

void sem_init(semaphore_t *s, int32_t initial_count);
void sem_wait(semaphore_t *s);
/* OS_OK, or OS_ERR_TIMEOUT if no unit arrived within `timeout` ticks. */
int  sem_wait_timeout(semaphore_t *s, uint32_t timeout);
/* Kernel internal: one attempt; OS_OK, OS_ERR_TIMEOUT or OS_BLOCKED. */
int  sem_take(semaphore_t *s, uint32_t timeout);
void sem_post(semaphore_t *s);

#endif
