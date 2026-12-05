/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "sysclock.h"
#include "scheduler.h"
#include "cortex_m3.h"
#include "os_config.h"
#include "fault.h"

#define CYCLES_PER_TICK (CPU_FREQ_HZ / SYSTICK_FREQ_HZ)
#define CYCLES_PER_US   (CPU_FREQ_HZ / 1000000u)
#define US_PER_TICK     (1000000u / SYSTICK_FREQ_HZ)

static volatile uint32_t tick_count;

void systick_init(void) {
    SYST_RVR = CYCLES_PER_TICK - 1;
    SYST_CVR = 0;
    SYST_CSR = SYST_CSR_CLKSOURCE | SYST_CSR_TICKINT | SYST_CSR_ENABLE;
}

uint32_t os_get_ticks(void) {
    return tick_count;
}

/*
 * Tick count plus the fraction of the current tick read from the SysTick
 * down-counter.  Gives per-task CPU accounting real resolution: tasks
 * usually run for far less than one 1 ms tick, so tick-based accounting
 * reported 0% for everything.
 */
uint64_t os_get_time_us(void) {
    uint32_t key   = irq_save();
    uint32_t ticks = tick_count;
    uint32_t cvr   = SYST_CVR;
    if (SCB_ICSR & SCB_ICSR_PENDSTSET) {
        /* Counter wrapped but the SysTick ISR has not run yet. */
        cvr = SYST_CVR;
        ticks++;
    }
    irq_restore(key);

    uint32_t elapsed = (CYCLES_PER_TICK - 1u) - cvr;
    return (uint64_t)ticks * US_PER_TICK + elapsed / CYCLES_PER_US;
}

/* ---- SysTick ISR --------------------------------------------------- */

static uint8_t canary_scan_idx;

void SysTick_Handler(void) {
    uint32_t key = irq_save();     /* UART ISR also touches the ready queue */
    tick_count++;

    /* Wake tasks whose delay has expired */
    for (int i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = &task_pool[i];
        if (t->state == TASK_BLOCKED && t->delay_ticks > 0) {
            if (--t->delay_ticks == 0) {
                if (t->wait_q)          /* timed wait on a kernel object */
                    os_wait_expired(t);
                else                    /* plain os_task_delay()          */
                    os_wake(t);
            }
        }
    }

    /* Round-robin stack canary check -- one task per tick */
    fault_check_canary(canary_scan_idx);
    canary_scan_idx = (uint8_t)((canary_scan_idx + 1) % MAX_TASKS);

    irq_restore(key);

    /* Time-slice: round-robin among equal-priority ready tasks */
    trigger_pendsv();
}
