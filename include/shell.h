/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef SHELL_H
#define SHELL_H

#include <stdint.h>
#include "mutex.h"

enum {
    CRASH_NONE  = 0,
    CRASH_STACK = 1,   /* unbounded recursion -> MPU stack guard */
    CRASH_UDF   = 2,   /* undefined instruction -> UsageFault    */
    CRASH_DIV0  = 3,   /* integer divide by zero -> UsageFault   */
    CRASH_LOCK  = 4,   /* crash while holding the print mutex    */
    STRESS_HOLD = 5,   /* not a crash: hold demo_lock for 300 ms  */
};

/* Shared with the demo application (main.c) for the `ipc` self-test. */
extern mutex_t          demo_lock;
extern volatile uint8_t stress_peak_prio;

void    shell_task(void *arg);
uint8_t shell_get_crash_trigger(void);

#endif
