/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef SHELL_H
#define SHELL_H

#include <stdint.h>
#include "mutex.h"
#include "msgqueue.h"

/* Commands the shell sends to the 'stress' task over `stress_ctl`. */
enum {
    CRASH_NONE   = 0,
    CRASH_STACK  = 1,   /* unbounded recursion -> MPU stack guard          */
    CRASH_UDF    = 2,   /* undefined instruction -> UsageFault             */
    CRASH_DIV0   = 3,   /* integer divide by zero -> UsageFault            */
    CRASH_LOCK   = 4,   /* crash while holding the print mutex             */
    CRASH_WILD   = 5,   /* write to kernel memory -> MPU (user task)       */
    CRASH_PERIPH = 6,   /* write UART0 directly -> MPU (no region)         */
    CRASH_SVC    = 7,   /* pass a kernel pointer to SYS_WRITE -> rejected  */
    STRESS_HOLD  = 8,   /* not a crash: hold demo_lock for 300 ms          */
};

/* Shared with the demo application (main.c). */
extern mutex_t    demo_lock;
extern msgqueue_t stress_ctl;

void shell_task(void *arg);

#endif
