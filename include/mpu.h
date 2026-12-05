/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef MPU_H
#define MPU_H

#include <stdint.h>

/* The stack guard uses the highest region so it wins over any future
 * per-task regions that overlap it (PMSAv7: higher number has priority). */
#define MPU_GUARD_REGION 7

void mpu_init(void);
int  mpu_available(void);
void mpu_set_stack_guard(const uint32_t *stack_base);
void mpu_dump(void);

#endif
