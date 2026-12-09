/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef TASK_H
#define TASK_H

#include <stdint.h>
#include "os_config.h"

typedef enum {
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_SUSPENDED,
    TASK_TERMINATED
} task_state_t;

typedef void (*task_func_t)(void *arg);

/* Timeouts for the blocking calls are in ticks (1 tick = 1 ms). */
#define OS_WAIT_FOREVER   0xFFFFFFFFu
#define OS_NO_WAIT        0u

/* Return codes of the blocking calls */
#define OS_OK              0
#define OS_ERR_NOT_OWNER  (-1)   /* mutex_unlock by a non-owner           */
#define OS_ERR_TIMEOUT    (-2)   /* timeout expired before the event      */
#define OS_BLOCKED          1    /* internal: caller was put to sleep     */

/* Ticks left of `timeout` since `start` (OS_NO_WAIT once it has passed).
 * Pure function: used by kernel and user-side retry loops alike. */
static inline uint32_t os_ticks_left(uint32_t start, uint32_t timeout,
                                     uint32_t now) {
    if (timeout == OS_WAIT_FOREVER)
        return OS_WAIT_FOREVER;
    uint32_t used = now - start;
    return used >= timeout ? OS_NO_WAIT : timeout - used;
}

struct mutex;

/*
 * The first three fields are read by context_switch.s at fixed offsets
 * (checked with _Static_assert in task.c).  Do not reorder them.
 */
typedef struct tcb {
    uint32_t    *stack_ptr;       /* +0  saved PSP                          */
    uint32_t    *stack_limit;     /* +4  lowest legal SP (top of MPU guard) */
    volatile uint8_t fault_pending; /* +8  non-zero: recover at next switch */
    uint8_t      unpriv;          /* +9  1: runs unprivileged (user task)   */
    uint8_t      id;
    uint8_t      priority;        /* effective (may be boosted by PI)       */
    uint8_t      base_priority;
    uint8_t      prio_peak;       /* highest effective priority seen (PI)   */
    task_state_t state;
    uint32_t    *stack_base;      /* STACK_SIZE words, 2 KB aligned         */
    char         name[16];
    uint32_t     delay_ticks;     /* sleep / wait timeout countdown (0=none)*/
    struct tcb  *next;            /* ready-queue / wait-queue link          */
    struct tcb **wait_q;          /* wait queue we are on, NULL if none     */
    struct mutex *wait_mutex;     /* mutex we are waiting for, if any       */
    struct mutex *owned;          /* mutexes we hold (linked via next_owned)*/
    volatile uint8_t timed_out;   /* last wait ended by timeout             */
    task_func_t  entry_func;
    void        *entry_arg;
    uint8_t      restartable;
    uint64_t     run_us;          /* accumulated CPU time (microseconds)    */
    uint64_t     last_in_us;
    uint32_t     switch_count;
    uint32_t     fault_count;
} tcb_t;

int      os_task_create(task_func_t func, void *arg, uint8_t priority,
                        const char *name);
/* Same, but the task runs unprivileged: it can only reach its own stack
 * and flash, and calls the kernel through sys_* (syscall.h). */
int      os_task_create_user(task_func_t func, void *arg, uint8_t priority,
                             const char *name);
void     os_task_delay(uint32_t ticks);
void     os_task_yield(void);
void     os_task_delete(uint8_t task_id);
tcb_t   *os_task_get(uint8_t id);
uint8_t  os_task_count(void);
void     os_task_reset_stack(tcb_t *t);
uint32_t os_task_stack_used_pct(const tcb_t *t);

#endif
