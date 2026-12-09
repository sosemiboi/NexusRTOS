/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * User-side system-call stubs.  This code runs in the calling task, so it
 * must not touch any kernel data: it only builds arguments and executes
 * `SVC #n`.  Blocking calls that come back with OS_BLOCKED have already
 * slept and been woken by the time the SVC instruction "returns"; they
 * then ask for the outcome (SYS_WAIT_RESULT) or retry with the time left.
 */

#include "syscall.h"
#include "fmt.h"
#include <stdarg.h>

#define SVC(n, a0, a1, a2) ({                                          \
    register uint32_t _r0 __asm("r0") = (uint32_t)(a0);                \
    register uint32_t _r1 __asm("r1") = (uint32_t)(a1);                \
    register uint32_t _r2 __asm("r2") = (uint32_t)(a2);                \
    __asm volatile ("svc %[imm]"                                        \
                    : "+r"(_r0)                                         \
                    : [imm] "I"(n), "r"(_r1), "r"(_r2)                  \
                    : "memory");                                        \
    _r0; })

void sys_exit(void) {
    (void)SVC(SYS_EXIT, 0, 0, 0);
    for (;;)
        ;                                  /* never scheduled again */
}

void sys_yield(void) {
    (void)SVC(SYS_YIELD, 0, 0, 0);
}

void sys_delay(uint32_t ticks) {
    (void)SVC(SYS_DELAY, ticks, 0, 0);
}

int sys_write(const char *buf, uint32_t len) {
    return (int)SVC(SYS_WRITE, buf, len, 0);
}

uint32_t sys_stat(uint32_t what) {
    return SVC(SYS_STAT, what, 0, 0);
}

static int wait_result(int r) {
    if (r == OS_BLOCKED)
        r = (int)SVC(SYS_WAIT_RESULT, 0, 0, 0);
    return r;
}

int sys_mutex_lock(struct mutex *m, uint32_t timeout) {
    return wait_result((int)SVC(SYS_MUTEX_LOCK, m, timeout, 0));
}

int sys_mutex_unlock(struct mutex *m) {
    return (int)SVC(SYS_MUTEX_UNLOCK, m, 0, 0);
}

int sys_sem_wait(struct semaphore *s, uint32_t timeout) {
    return wait_result((int)SVC(SYS_SEM_WAIT, s, timeout, 0));
}

int sys_sem_post(struct semaphore *s) {
    return (int)SVC(SYS_SEM_POST, s, 0, 0);
}

/* A queue slot is not reserved for the task that is woken, so retry with
 * whatever is left of the timeout. */
int sys_mq_send(struct msgqueue *q, const void *msg, uint32_t timeout) {
    uint32_t start = sys_stat(STAT_TICKS);
    for (;;) {
        uint32_t left = os_ticks_left(start, timeout, sys_stat(STAT_TICKS));
        int r = (int)SVC(SYS_MQ_SEND, q, msg, left);
        if (r != OS_BLOCKED)
            return r;
    }
}

int sys_mq_recv(struct msgqueue *q, void *msg, uint32_t timeout) {
    uint32_t start = sys_stat(STAT_TICKS);
    for (;;) {
        uint32_t left = os_ticks_left(start, timeout, sys_stat(STAT_TICKS));
        int r = (int)SVC(SYS_MQ_RECV, q, msg, left);
        if (r != OS_BLOCKED)
            return r;
    }
}

/* printf for user tasks: format into a buffer on the task's own stack,
 * hand it to the kernel in chunks. */
struct out_buf {
    char     buf[64];
    uint32_t n;
};

static void buf_sink(char c, void *ctx) {
    struct out_buf *o = ctx;
    o->buf[o->n++] = c;
    if (o->n == sizeof(o->buf)) {
        (void)sys_write(o->buf, o->n);
        o->n = 0;
    }
}

void sys_printf(const char *fmt, ...) {
    struct out_buf o;
    o.n = 0;
    va_list ap;
    va_start(ap, fmt);
    fmt_vformat(buf_sink, &o, fmt, ap);
    va_end(ap);
    if (o.n)
        (void)sys_write(o.buf, o.n);
}
