/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "task.h"

extern tcb_t  task_pool[];
extern tcb_t *current_task;      /* also referenced from context_switch.s */

void    os_init(void);
void    os_start(void);
void    os_schedule(void);       /* called from PendSV -- picks next task */
void    os_ready_queue_add(tcb_t *task);
void    os_ready_queue_remove(tcb_t *task);
tcb_t  *os_get_current_task(void);
void    os_task_count_inc(void);
void    os_task_count_dec(void);

/* Priority-ordered wait queues shared by mutex / semaphore / msgqueue.
 * All of these must be called with IRQs masked. */
void    os_waitq_insert(tcb_t **q, tcb_t *t);
tcb_t  *os_waitq_pop(tcb_t **q);
void    os_waitq_remove(tcb_t **q, tcb_t *t);
void    os_block_current(tcb_t **q);
void    os_block_current_timeout(tcb_t **q, uint32_t ticks);
void    os_wake(tcb_t *t);
void    os_wait_expired(tcb_t *t);       /* SysTick: wait timed out      */
uint32_t os_task_detach(tcb_t *t);       /* drop all kernel links of t   */
void    os_task_set_priority(tcb_t *t, uint8_t prio);

#endif
