/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * PMSAv7 MPU driver: a 32-byte no-access guard at the bottom of the
 * running task's stack, reprogrammed on every context switch.  Everything
 * else uses the privileged default map (PRIVDEFENA), so this adds stack
 * overflow detection without changing what tasks may access.
 */

#include "mpu.h"
#include "cortex_m3.h"
#include "scheduler.h"
#include "uart.h"
#include "os_config.h"

#define RASR_ENABLE        (1u << 0)
#define RASR_SIZE(log2)    (((log2) - 1u) << 1)   /* region = 2^(SIZE+1) */
#define RASR_AP_NONE       (0u << 24)
#define RASR_XN            (1u << 28)

#define GUARD_BYTES        (STACK_GUARD_WORDS * 4u)
#define GUARD_LOG2         5u                       /* 32 bytes */

_Static_assert(GUARD_BYTES == 32u, "guard must be one 32-byte MPU region");

static uint8_t mpu_ok;
static uint8_t guard_region;

void mpu_init(void) {
    uint32_t dregion = (MPU_TYPE >> 8) & 0xFFu;
    if (dregion == 0) {
        mpu_ok = 0;              /* no MPU: PendSV + canary checks only */
        return;
    }
    guard_region = (dregion > MPU_GUARD_REGION) ? MPU_GUARD_REGION
                                                : (uint8_t)(dregion - 1);

    MPU_CTRL = 0;
    for (uint32_t r = 0; r < dregion; r++) {
        MPU_RNR  = r;
        MPU_RASR = 0;
        MPU_RBAR = 0;
    }
    /* HFNMIENA=0: the MPU is off inside HardFault, so the fault handler can
     * always inspect a faulting task's stack. */
    MPU_CTRL = MPU_CTRL_ENABLE | MPU_CTRL_PRIVDEFENA;
    __DSB();
    __ISB();
    mpu_ok = 1;
}

int mpu_available(void) {
    return mpu_ok;
}

void mpu_set_stack_guard(const uint32_t *stack_base) {
    if (!mpu_ok)
        return;
    MPU_RNR  = guard_region;
    MPU_RBAR = (uint32_t)stack_base & ~(GUARD_BYTES - 1u);
    MPU_RASR = RASR_XN | RASR_AP_NONE | RASR_SIZE(GUARD_LOG2) | RASR_ENABLE;
    __DSB();
    __ISB();
}

void mpu_dump(void) {
    if (!mpu_ok) {
        uart_puts("MPU: not present -- using PendSV limit + canary checks\r\n");
        return;
    }
    uint32_t key = irq_save();
    MPU_RNR = guard_region;
    uint32_t rbar = MPU_RBAR, rasr = MPU_RASR;
    irq_restore(key);

    uart_printf("MPU: %u regions, CTRL=0x%08x (ENABLE|PRIVDEFENA)\r\n",
                (MPU_TYPE >> 8) & 0xFFu, MPU_CTRL);
    uart_printf("Guard region %u: RBAR=0x%08x RASR=0x%08x "
                "(32 B, no access, XN)\r\n", guard_region, rbar, rasr);
    uart_puts("ID  NAME            GUARD (no access)        STACK TOP\r\n");
    uart_puts("--  --------------  -----------------------  ----------\r\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = os_task_get((uint8_t)i);
        if (t->state == TASK_TERMINATED)
            continue;
        uint32_t lo = (uint32_t)t->stack_base;
        uart_printf("%-2u  %-14s  0x%08x-0x%08x  0x%08x\r\n",
                    t->id, t->name, lo, lo + GUARD_BYTES - 1u,
                    lo + STACK_SIZE * 4u);
    }
}
