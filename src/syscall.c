/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * Kernel side of the system-call interface (runs in the SVC handler,
 * privileged, at the highest configurable exception priority).
 *
 * Every argument from an unprivileged caller is checked before use, so a
 * task cannot use the kernel as a "confused deputy" to read or write
 * memory the MPU denies it:
 *   - object pointers must name a KOBJ_* object of the expected type;
 *   - buffers must lie inside the caller's own stack (or flash, if the
 *     kernel only reads them).
 * A failed check is a fault of the calling task, not an error code.
 *
 * Blocking calls never sleep inside this handler.  They queue the caller,
 * pend PendSV and return OS_BLOCKED; the switch happens as the SVC returns,
 * and the user-side stub (libnexus.c) collects the outcome when the task
 * runs again.
 */

#include "syscall.h"
#include "scheduler.h"
#include "sysclock.h"
#include "mutex.h"
#include "semaphore.h"
#include "msgqueue.h"
#include "heap.h"
#include "fault.h"
#include "uart.h"
#include "os_config.h"
#include <stddef.h>

#define FLASH_END   0x00040000u          /* 256 KB */

extern uint8_t __kobj_mutex_start[], __kobj_mutex_end[];
extern uint8_t __kobj_sem_start[],   __kobj_sem_end[];
extern uint8_t __kobj_mq_start[],    __kobj_mq_end[];

static int in_table(const void *p, const uint8_t *lo, const uint8_t *hi,
                    uint32_t size) {
    uint32_t a = (uint32_t)p;
    if (a < (uint32_t)lo || a + size > (uint32_t)hi)
        return 0;
    return ((a - (uint32_t)lo) % size) == 0;
}

int kobj_is_mutex(const void *p) {
    return in_table(p, __kobj_mutex_start, __kobj_mutex_end, sizeof(mutex_t));
}

int kobj_is_sem(const void *p) {
    return in_table(p, __kobj_sem_start, __kobj_sem_end, sizeof(semaphore_t));
}

int kobj_is_mq(const void *p) {
    return in_table(p, __kobj_mq_start, __kobj_mq_end, sizeof(msgqueue_t));
}

/* May `t` hand the kernel [p, p+len)?  Privileged callers are trusted. */
static int user_buf_ok(const tcb_t *t, uint32_t p, uint32_t len,
                       int kernel_writes) {
    if (!t->unpriv || len == 0)
        return 1;
    uint32_t end = p + len;
    if (end < p)
        return 0;                                    /* wraps around */
    uint32_t lo = (uint32_t)t->stack_limit;          /* above the guard */
    uint32_t hi = (uint32_t)&t->stack_base[STACK_SIZE];
    if (p >= lo && end <= hi)
        return 1;
    return !kernel_writes && end <= FLASH_END;       /* e.g. string literal */
}

static uint32_t stat(const tcb_t *self, uint32_t what) {
    switch (what) {
    case STAT_TICKS:       return os_get_ticks();
    case STAT_TASKS:       return os_task_count();
    case STAT_HEAP_USED:   return os_heap_used();
    case STAT_SELF_ID:     return self->id;
    case STAT_SELF_PRIO:   return self->priority;
    case STAT_SELF_FAULTS: return self->fault_count;
    }
    return 0;
}

void svc_dispatch(uint32_t *frame) {
    tcb_t   *self = current_task;
    /* The SVC immediate is the low byte of the instruction before the
     * stacked return address. */
    uint32_t num  = ((const uint8_t *)frame[6])[-2];
    uint32_t a0 = frame[0], a1 = frame[1], a2 = frame[2];
    int32_t  r  = OS_OK;

    switch (num) {
    case SYS_EXIT:
        os_task_delete(self->id);
        return;

    case SYS_YIELD:
        os_task_yield();
        break;

    case SYS_DELAY:
        os_task_delay(a0);
        break;

    case SYS_WRITE: {
        if (!user_buf_ok(self, a0, a1, 0)) {
            fault_syscall(self, num, a0, "buffer outside the task's memory");
            return;
        }
        const char *s = (const char *)a0;
        for (uint32_t i = 0; i < a1; i++)
            uart_putc(s[i]);
        r = (int32_t)a1;
        break;
    }

    case SYS_STAT:
        r = (int32_t)stat(self, a0);
        break;

    case SYS_MUTEX_LOCK:
    case SYS_MUTEX_UNLOCK:
        if (!kobj_is_mutex((void *)a0)) {
            fault_syscall(self, num, a0, "not a mutex");
            return;
        }
        r = (num == SYS_MUTEX_LOCK) ? mutex_acquire((mutex_t *)a0, a1)
                                    : mutex_unlock((mutex_t *)a0);
        break;

    case SYS_SEM_WAIT:
    case SYS_SEM_POST:
        if (!kobj_is_sem((void *)a0)) {
            fault_syscall(self, num, a0, "not a semaphore");
            return;
        }
        if (num == SYS_SEM_WAIT)
            r = sem_take((semaphore_t *)a0, a1);
        else
            sem_post((semaphore_t *)a0);
        break;

    case SYS_MQ_SEND:
    case SYS_MQ_RECV: {
        if (!kobj_is_mq((void *)a0)) {
            fault_syscall(self, num, a0, "not a message queue");
            return;
        }
        msgqueue_t *q = (msgqueue_t *)a0;
        if (!user_buf_ok(self, a1, q->msg_size, num == SYS_MQ_RECV)) {
            fault_syscall(self, num, a1, "message buffer outside the task's memory");
            return;
        }
        r = (num == SYS_MQ_SEND) ? mq_try_send(q, (const void *)a1, a2)
                                 : mq_try_recv(q, (void *)a1, a2);
        break;
    }

    case SYS_WAIT_RESULT:
        r = self->timed_out ? OS_ERR_TIMEOUT : OS_OK;
        break;

    default:
        fault_syscall(self, num, num, "unknown system call");
        return;
    }

    frame[0] = (uint32_t)r;
}
