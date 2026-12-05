/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef SHELL_H
#define SHELL_H

#include <stdint.h>

enum {
    CRASH_NONE  = 0,
    CRASH_STACK = 1,   /* unbounded recursion -> MPU stack guard */
    CRASH_UDF   = 2,   /* undefined instruction -> UsageFault    */
    CRASH_DIV0  = 3,   /* integer divide by zero -> UsageFault   */
};

void    shell_task(void *arg);
uint8_t shell_get_crash_trigger(void);

#endif
