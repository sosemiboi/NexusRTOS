/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef OS_CONFIG_H
#define OS_CONFIG_H

#define NEXUS_VERSION_MAJOR 1
#define NEXUS_VERSION_MINOR 3
#define NEXUS_VERSION_PATCH 0
#define NEXUS_VERSION_STR   "1.3.0"

#define MAX_TASKS           16
#define MAX_PRIORITY_LEVELS 8       /* must be <= 32 (ready bitmap) */
#define STACK_SIZE          512     /* words (2048 bytes per task)  */
#define HEAP_SIZE           (16 * 1024)
#define SYSTICK_FREQ_HZ     1000
#define CPU_FREQ_HZ         50000000  /* 50 MHz: PLL set up in startup.c */

#define MQ_MAX_MSGS         16
#define MQ_MSG_SIZE         32

#define TRACE_BUF_SIZE      256

/*
 * Task stack layout (low address first):
 *   [0 .. GUARD)              MPU no-access guard (32 bytes, region 7)
 *   [GUARD .. GUARD+CANARY)   canary words, checked by the SysTick sweep
 *   [.. STACK_SIZE)           usable stack, painted with STACK_FILL
 */
#define STACK_GUARD_WORDS   8       /* 32 bytes = smallest MPU region */
#define STACK_CANARY        0xDEADBEEFu
#define STACK_CANARY_WORDS  4
#define STACK_FILL          0xA5A5A5A5u

#if MAX_PRIORITY_LEVELS > 32
#error "MAX_PRIORITY_LEVELS must fit the 32-bit ready bitmap"
#endif

#endif
