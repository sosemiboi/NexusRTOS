/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "scheduler.h"
#include "sysclock.h"
#include "heap.h"
#include "cortex_m3.h"
#include "ktrace.h"
#include "fault.h"
#include "mpu.h"
#include "mutex.h"
#include <stddef.h>

/* ---- Kernel global state ------------------------------------------- */
tcb_t   task_pool[MAX_TASKS];
tcb_t  *current_task;

/* One FIFO per priority plus a bitmap of non-empty levels, so picking the
 * next task is O(1): a single CLZ instruction. */
static tcb_t   *rq_head[MAX_PRIORITY_LEVELS];
static tcb_t   *rq_tail[MAX_PRIORITY_LEVELS];
static uint32_t rq_bitmap;
static uint8_t  task_count_val;

/* ---- Ready-queue helpers (call with IRQs masked) ------------------- */

void os_ready_queue_add(tcb_t *task) {
    uint8_t prio = task->priority;
    task->next = NULL;
    if (rq_head[prio] == NULL)
        rq_head[prio] = task;
    else
        rq_tail[prio]->next = task;
    rq_tail[prio] = task;
    rq_bitmap |= (1u << prio);
}

void os_ready_queue_remove(tcb_t *task) {
    uint8_t prio = task->priority;
    tcb_t *prev = NULL;
    tcb_t *cur  = rq_head[prio];

    while (cur != NULL && cur != task) {
        prev = cur;
        cur  = cur->next;
    }
    if (cur == NULL)
        return;                         /* not queued: nothing to do */

    if (prev)
        prev->next = task->next;
    else
        rq_head[prio] = task->next;
    if (rq_tail[prio] == task)
        rq_tail[prio] = prev;
    if (rq_head[prio] == NULL)
        rq_bitmap &= ~(1u << prio);
    task->next = NULL;
}

static tcb_t *ready_queue_pop_highest(void) {
    if (rq_bitmap == 0)
        return NULL;
    uint32_t prio = 31u - (uint32_t)__builtin_clz(rq_bitmap);
    tcb_t *t = rq_head[prio];
    rq_head[prio] = t->next;
    if (rq_head[prio] == NULL) {
        rq_tail[prio] = NULL;
        rq_bitmap &= ~(1u << prio);
    }
    t->next = NULL;
    return t;
}

/* ---- Wait queues (priority ordered, FIFO among equals) ------------- */

void os_waitq_insert(tcb_t **q, tcb_t *t) {
    while (*q != NULL && (*q)->priority >= t->priority)
        q = &(*q)->next;
    t->next = *q;
    *q = t;
}

tcb_t *os_waitq_pop(tcb_t **q) {
    tcb_t *t = *q;
    if (t) {
        *q = t->next;
        t->next   = NULL;
        t->wait_q = NULL;
    }
    return t;
}

void os_waitq_remove(tcb_t **q, tcb_t *t) {
    while (*q != NULL && *q != t)
        q = &(*q)->next;
    if (*q == t) {
        *q = t->next;
        t->next = NULL;
    }
    t->wait_q = NULL;
}

/* Block the running task on wait queue `q`.  With a finite `ticks` the
 * SysTick handler takes it off the queue again when the time is up and
 * sets `timed_out`; the caller reads that flag after it resumes. */
void os_block_current_timeout(tcb_t **q, uint32_t ticks) {
    tcb_t *self = current_task;
    self->state       = TASK_BLOCKED;
    self->timed_out   = 0;
    self->wait_q      = q;
    self->delay_ticks = (ticks == OS_WAIT_FOREVER) ? 0 : ticks;
    os_waitq_insert(q, self);
}

void os_block_current(tcb_t **q) {
    os_block_current_timeout(q, OS_WAIT_FOREVER);
}

void os_wake(tcb_t *t) {
    t->delay_ticks = 0;          /* woken by the event: cancel the timeout */
    t->state = TASK_READY;
    os_ready_queue_add(t);
    ktrace_log(EVT_TASK_WAKE, t->id, 0);
}

/* SysTick: the wait of `t` ran out before the event arrived. */
void os_wait_expired(tcb_t *t) {
    if (t->wait_q)
        os_waitq_remove(t->wait_q, t);
    t->timed_out = 1;
    mutex_t *m = t->wait_mutex;
    t->wait_mutex = NULL;
    if (m && m->owner)           /* the owner may lose inherited priority */
        mutex_update_owner_priority(m->owner);
    ktrace_log(EVT_TIMEOUT, t->id, 0);
    os_wake(t);
}

/* Remove every link the kernel holds to `t` (ready queue, wait queue,
 * timeout) and free the mutexes it owns, handing each one to its next
 * waiter.  Used when a task is deleted or recovered after a fault, so a
 * crash while holding a lock cannot deadlock the tasks waiting for it.
 * Returns the number of mutexes released.  IRQs masked. */
uint32_t os_task_detach(tcb_t *t) {
    os_ready_queue_remove(t);
    if (t->wait_q)
        os_waitq_remove(t->wait_q, t);
    mutex_t *m = t->wait_mutex;
    t->wait_mutex  = NULL;
    t->delay_ticks = 0;
    if (m && m->owner)
        mutex_update_owner_priority(m->owner);
    return mutex_release_all(t);
}

void os_task_set_priority(tcb_t *t, uint8_t prio) {
    if (prio > t->prio_peak)
        t->prio_peak = prio;
    if (t->priority == prio)
        return;
    if (t->state == TASK_READY) {
        os_ready_queue_remove(t);
        t->priority = prio;
        os_ready_queue_add(t);
    } else {
        t->priority = prio;
    }
}

/* ---- Scheduler (runs inside PendSV, IRQs masked) ------------------- */

void os_schedule(void) {
    uint64_t now  = os_get_time_us();
    tcb_t   *prev = current_task;

    if (prev != NULL) {
        prev->run_us += now - prev->last_in_us;

        if (prev->fault_pending) {
            /* PendSV did not save this context: rebuild or retire it. */
            fault_recover_task(prev);
        } else if (prev->state == TASK_RUNNING) {
            prev->state = TASK_READY;
            os_ready_queue_add(prev);
        }
    }

    tcb_t *next = ready_queue_pop_highest();
    /* The idle task never blocks, so `next` is never NULL. */
    next->state      = TASK_RUNNING;
    next->last_in_us = now;
    next->switch_count++;
    current_task = next;

    if (prev != next)
        ktrace_log(EVT_TASK_SWITCH, next->id, prev ? prev->id : 0xFF);

    mpu_set_task_regions(next);
}

/* ---- Init / Start -------------------------------------------------- */

static void idle_entry(void *arg) {
    (void)arg;
    while (1)
        __WFI();
}

void os_init(void) {
    for (int i = 0; i < MAX_PRIORITY_LEVELS; i++)
        rq_head[i] = rq_tail[i] = NULL;
    rq_bitmap = 0;

    for (int i = 0; i < MAX_TASKS; i++)
        task_pool[i].state = TASK_TERMINATED;

    current_task   = NULL;
    task_count_val = 0;

    os_heap_init();
    ktrace_init();
    fault_init();
    mpu_init();

    /* The idle task lives at priority 0 -- always schedulable */
    os_task_create(idle_entry, NULL, 0, "idle");
}

void os_start(void) {
    __disable_irq();

    /* PendSV and SysTick at the lowest exception priority */
    SCB_SHPR3 |= (0xFFU << 16);   /* PendSV  */
    SCB_SHPR3 |= (0xFFU << 24);   /* SysTick */

    systick_init();

    /* Signal "no previous task" so PendSV skips the first save */
    __set_PSP(0);

    SCB_ICSR = SCB_ICSR_PENDSVSET;
    __DSB();
    __enable_irq();
    __ISB();

    /* Never reached: PendSV switches to the first task. */
    while (1)
        ;
}

/* ---- Accessors ----------------------------------------------------- */

tcb_t *os_get_current_task(void) {
    return current_task;
}

uint8_t os_task_count(void) {
    return task_count_val;
}

void os_task_count_inc(void) {
    task_count_val++;
}

void os_task_count_dec(void) {
    if (task_count_val > 0)
        task_count_val--;
}
