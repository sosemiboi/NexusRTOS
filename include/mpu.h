/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef MPU_H
#define MPU_H

#include <stdint.h>
#include "task.h"

/* Higher region numbers win where regions overlap, so the guard (7) cuts
 * its 32 bytes out of the task's stack region (4). */
#define MPU_FLASH_REGION 0
#define MPU_STACK_REGION 4
#define MPU_GUARD_REGION 7

void mpu_init(void);
int  mpu_available(void);
/* Called on every context switch: stack + guard of the incoming task. */
void mpu_set_task_regions(const tcb_t *t);
void mpu_dump(void);

#endif
