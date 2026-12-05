/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * PMSAv7 MPU driver.
 *
 * Privileged code (kernel, ISRs, privileged tasks) keeps the default memory
 * map through PRIVDEFENA.  Unprivileged tasks get nothing but the regions
 * below, so a user task can execute and read flash, read and write its own
 * stack, and nothing else: no kernel data, no other task's stack, no
 * peripherals.  Regions 4 and 7 are reprogrammed on every context switch.
 *
 *   region 0  flash   0x00000000  256 KB  read-only (all), executable
 *   region 4  stack   task base     2 KB  read/write (all), XN
 *   region 7  guard   task base    32 B   no access (all), XN
 *
 * Overlapping regions resolve to the highest number, so the guard carves
 * the bottom 32 bytes out of the stack region.
 */

#include "mpu.h"
#include "cortex_m3.h"
#include "scheduler.h"
#include "uart.h"
#include "os_config.h"

#define RASR_ENABLE        (1u << 0)
#define RASR_SIZE(log2)    (((log2) - 1u) << 1)   /* region = 2^(SIZE+1) */
#define RASR_B             (1u << 16)
#define RASR_C             (1u << 17)
#define RASR_S             (1u << 18)
#define RASR_AP_NONE       (0u << 24)              /* no access          */
#define RASR_AP_RW         (3u << 24)              /* rw priv + unpriv   */
#define RASR_AP_RO         (6u << 24)              /* ro priv + unpriv   */
#define RASR_XN            (1u << 28)

#define GUARD_BYTES        (STACK_GUARD_WORDS * 4u)
#define GUARD_LOG2         5u                       /* 32 bytes */
#define STACK_BYTES        (STACK_SIZE * 4u)
#define STACK_LOG2         11u                      /* 2 KB     */
#define FLASH_LOG2         18u                      /* 256 KB   */

_Static_assert(GUARD_BYTES == 32u, "guard must be one 32-byte MPU region");
_Static_assert(STACK_BYTES == (1u << STACK_LOG2), "stack must be one MPU region");

static uint8_t mpu_ok;

static void region_set(uint32_t n, uint32_t base, uint32_t rasr) {
    MPU_RNR  = n;
    MPU_RBAR = base;
    MPU_RASR = rasr;
}

void mpu_init(void) {
    uint32_t dregion = (MPU_TYPE >> 8) & 0xFFu;
    if (dregion < 8) {
        mpu_ok = 0;              /* no MPU: PendSV + canary checks only */
        return;
    }

    MPU_CTRL = 0;
    for (uint32_t r = 0; r < dregion; r++)
        region_set(r, 0, 0);

    region_set(MPU_FLASH_REGION, 0x00000000u,
               RASR_AP_RO | RASR_C | RASR_SIZE(FLASH_LOG2) | RASR_ENABLE);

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

void mpu_set_task_regions(const tcb_t *t) {
    if (!mpu_ok)
        return;
    uint32_t base = (uint32_t)t->stack_base;
    region_set(MPU_STACK_REGION, base & ~(STACK_BYTES - 1u),
               RASR_XN | RASR_AP_RW | RASR_S | RASR_C |
               RASR_SIZE(STACK_LOG2) | RASR_ENABLE);
    region_set(MPU_GUARD_REGION, base & ~(GUARD_BYTES - 1u),
               RASR_XN | RASR_AP_NONE | RASR_SIZE(GUARD_LOG2) | RASR_ENABLE);
    __DSB();
    __ISB();
}

static const char *ap_name(uint32_t rasr) {
    switch ((rasr >> 24) & 7u) {
    case 0:  return "no access";
    case 3:  return "read/write";
    case 6:  return "read-only";
    }
    return "other";
}

void mpu_dump(void) {
    if (!mpu_ok) {
        uart_puts("MPU: not present -- using PendSV limit + canary checks\r\n");
        return;
    }
    static const uint8_t shown[] = { MPU_FLASH_REGION, MPU_STACK_REGION,
                                     MPU_GUARD_REGION };
    uint32_t rbar[3], rasr[3];
    uint32_t key = irq_save();
    for (int i = 0; i < 3; i++) {
        MPU_RNR = shown[i];
        rbar[i] = MPU_RBAR;
        rasr[i] = MPU_RASR;
    }
    irq_restore(key);

    uart_printf("MPU: %u regions, CTRL=0x%08x (ENABLE|PRIVDEFENA)\r\n",
                (MPU_TYPE >> 8) & 0xFFu, MPU_CTRL);
    for (int i = 0; i < 3; i++) {
        uint32_t size = 1u << (((rasr[i] >> 1) & 0x1Fu) + 1u);
        uart_printf("Region %u: RBAR=0x%08x RASR=0x%08x  %6u B  %-10s%s\r\n",
                    shown[i], rbar[i], rasr[i], size, ap_name(rasr[i]),
                    (rasr[i] & RASR_XN) ? "  XN" : "");
    }
    uart_printf("Guard region 7: RBAR=0x%08x (running task: '%s')\r\n",
                rbar[2], current_task->name);
    uart_puts("ID  NAME            MODE  GUARD (no access)        STACK TOP\r\n");
    uart_puts("--  --------------  ----  -----------------------  ----------\r\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = os_task_get((uint8_t)i);
        if (t->state == TASK_TERMINATED)
            continue;
        uint32_t lo = (uint32_t)t->stack_base;
        uart_printf("%-2u  %-14s  %-4s  0x%08x-0x%08x  0x%08x\r\n",
                    t->id, t->name, t->unpriv ? "user" : "priv",
                    lo, lo + GUARD_BYTES - 1u, lo + STACK_BYTES);
    }
}
