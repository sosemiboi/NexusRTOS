/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * System-call interface for unprivileged ("user") tasks.
 *
 * A user task runs with CONTROL.nPRIV = 1 and can only touch its own stack
 * and read flash; every kernel service goes through `SVC #n`.  The kernel
 * checks every argument before using it:
 *   - kernel objects (mutex / semaphore / queue) must be objects the
 *     application declared with KOBJ_MUTEX / KOBJ_SEM / KOBJ_MQ, of the
 *     right type;
 *   - buffers must lie in the caller's own stack (or in flash, for data the
 *     kernel only reads).
 * A bad argument is treated like a memory fault: the task is restarted or
 * terminated, the kernel never dereferences the pointer.
 */

#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include "task.h"

/* Place a kernel object where the syscall layer can verify it. */
#define KOBJ_MUTEX __attribute__((section(".bss.kobj.mutex"), aligned(4)))
#define KOBJ_SEM   __attribute__((section(".bss.kobj.sem"),   aligned(4)))
#define KOBJ_MQ    __attribute__((section(".bss.kobj.mq"),    aligned(4)))

/* SVC numbers (the immediate of the SVC instruction) */
enum {
    SYS_EXIT        = 0,
    SYS_YIELD       = 1,
    SYS_DELAY       = 2,
    SYS_WRITE       = 3,
    SYS_STAT        = 4,
    SYS_MUTEX_LOCK  = 5,
    SYS_MUTEX_UNLOCK = 6,
    SYS_SEM_WAIT    = 7,
    SYS_SEM_POST    = 8,
    SYS_MQ_SEND     = 9,
    SYS_MQ_RECV     = 10,
    SYS_WAIT_RESULT = 11,
    SYS_COUNT
};

/* SYS_STAT selectors */
enum {
    STAT_TICKS      = 0,
    STAT_TASKS      = 1,
    STAT_HEAP_USED  = 2,
    STAT_SELF_ID    = 3,
    STAT_SELF_PRIO  = 4,
    STAT_SELF_FAULTS = 5,
};

struct mutex;
struct semaphore;
struct msgqueue;

/* ---- User-side API (libnexus.c) -- safe to call from any task -------- */
void     sys_exit(void) __attribute__((noreturn));
void     sys_yield(void);
void     sys_delay(uint32_t ticks);
int      sys_write(const char *buf, uint32_t len);
uint32_t sys_stat(uint32_t what);
int      sys_mutex_lock(struct mutex *m, uint32_t timeout);
int      sys_mutex_unlock(struct mutex *m);
int      sys_sem_wait(struct semaphore *s, uint32_t timeout);
int      sys_sem_post(struct semaphore *s);
int      sys_mq_send(struct msgqueue *q, const void *msg, uint32_t timeout);
int      sys_mq_recv(struct msgqueue *q, void *msg, uint32_t timeout);
void     sys_printf(const char *fmt, ...);


/* ---- Kernel side (syscall.c) ----------------------------------------- */
void svc_dispatch(uint32_t *frame);
int  kobj_is_mutex(const void *p);
int  kobj_is_sem(const void *p);
int  kobj_is_mq(const void *p);

#endif
