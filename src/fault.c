/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * Fault manager.
 *
 * Every task fault takes the same path, whatever detected it:
 *
 *   detector                         -> mark t->fault_pending, pend PendSV
 *   PendSV sees fault_pending        -> skips saving the dead context
 *   os_schedule -> fault_recover_task -> rebuild stack + READY, or TERMINATED
 *
 * Detectors: the MPU stack guard (MemManage), Bus/Usage/Hard faults, the
 * PendSV stack-limit check, and the SysTick canary sweep.  Because the
 * dead context is never saved, the freshly built restart frame can no
 * longer be overwritten (the bug in the old recovery-stub design).
 */

#include "fault.h"
#include "scheduler.h"
#include "sysclock.h"
#include "ktrace.h"
#include "uart.h"
#include "cortex_m3.h"
#include "os_config.h"
#include <stddef.h>

static fault_record_t fault_log[FAULT_LOG_SIZE];
static uint32_t fault_head;
static uint32_t fault_count;

/* Tiny stack the faulting task "returns" onto, so the exception return
 * never touches the broken PSP.  Only used for an instant: PendSV runs
 * next and never saves this context. */
static uint32_t fault_tramp_stack[16] __attribute__((aligned(8)));

/* Thread-mode parking loop for a dead context (runs on the trampoline
 * stack until PendSV, already pending, switches away for good). */
static void fault_park(void) {
    while (1)
        trigger_pendsv();
}

void fault_init(void) {
    fault_head  = 0;
    fault_count = 0;

    /* Give MemManage / BusFault / UsageFault their own handlers instead of
     * escalating everything to HardFault, and trap integer divide-by-0. */
    SCB_SHCSR |= SCB_SHCSR_MEMFAULTENA | SCB_SHCSR_BUSFAULTENA |
                 SCB_SHCSR_USGFAULTENA;
    SCB_CCR   |= SCB_CCR_DIV_0_TRP;
}

const char *fault_type_name(uint8_t type) {
    switch (type) {
    case FAULT_STKOVF: return "STK_OVF";
    case FAULT_MPU:    return "MPU";
    case FAULT_BUS:    return "BUS";
    case FAULT_USAGE:  return "USAGE";
    case FAULT_HARD:   return "HARD";
    case FAULT_SYSCALL: return "SYSCALL";
    }
    return "?";
}

static void record_fault(uint8_t task_id, uint8_t type, uint32_t pc,
                         uint32_t addr, uint32_t cfsr, uint8_t flags) {
    fault_record_t *r = &fault_log[fault_head];
    r->tick    = os_get_ticks();
    r->pc      = (flags & FREC_PC_VALID) ? pc : 0;
    r->addr    = (flags & FREC_ADDR_VALID) ? addr : 0;
    r->cfsr    = cfsr;
    r->task_id = task_id;
    r->type    = type;
    r->flags   = flags;
    fault_head = (fault_head + 1) % FAULT_LOG_SIZE;
    if (fault_count < FAULT_LOG_SIZE)
        fault_count++;
}

/* Called with IRQs masked, for a task that is NOT executing right now. */
void fault_recover_task(tcb_t *t) {
    t->fault_pending = FAULT_NONE;

    /* Free what the dead context held: a lock taken before the crash
     * would otherwise block every task that needs it, forever. */
    uint32_t freed = os_task_detach(t);
    if (freed)
        uart_printf("[FAULT] released %u mutex%s held by '%s'\r\n",
                    freed, freed == 1 ? "" : "es", t->name);

    if (t->restartable && t->entry_func != NULL) {
        t->fault_count++;
        t->priority    = t->base_priority;
        t->delay_ticks = 0;
        os_task_reset_stack(t);
        t->state = TASK_READY;
        os_ready_queue_add(t);
        ktrace_log(EVT_TASK_RESTART, t->id, (uint16_t)t->fault_count);
        uart_printf("[FAULT] task '%s' auto-restarted (crash #%u)\r\n",
                    t->name, t->fault_count);
    } else {
        t->state = TASK_TERMINATED;
        os_task_count_dec();
        ktrace_log(EVT_TASK_DELETE, t->id, 0);
        uart_printf("[FAULT] task '%s' terminated\r\n", t->name);
    }
}

/* ---- Canary sweep (from SysTick, one task per tick) ---------------- */

void fault_check_canary(uint8_t task_idx) {
    tcb_t *t = &task_pool[task_idx];
    if (t->state == TASK_TERMINATED || t->fault_pending)
        return;

    for (int i = STACK_GUARD_WORDS;
         i < STACK_GUARD_WORDS + STACK_CANARY_WORDS; i++) {
        if (t->stack_base[i] != STACK_CANARY) {
            ktrace_log(EVT_STACK_OVF, t->id, 0);
            record_fault(t->id, FAULT_STKOVF, 0,
                         (uint32_t)&t->stack_base[i], 0, FREC_ADDR_VALID);
            uart_printf("\r\n[FAULT] stack canary smashed: task '%s' "
                        "(id=%u)\r\n", t->name, t->id);

            if (t == current_task) {
                t->fault_pending = FAULT_STKOVF;   /* recover in PendSV */
                trigger_pendsv();
            } else {
                fault_recover_task(t);
            }
            return;
        }
    }
}

/* ---- Hardware fault entry (HardFault/MemManage/BusFault/UsageFault) */

static const char *cfsr_reason(uint32_t cfsr) {
    if (cfsr & CFSR_MSTKERR)     return "stacking hit MPU region";
    if (cfsr & CFSR_MUNSTKERR)   return "unstacking hit MPU region";
    if (cfsr & CFSR_DACCVIOL)    return "data access violation";
    if (cfsr & CFSR_IACCVIOL)    return "instruction fetch violation";
    if (cfsr & CFSR_STKERR)      return "bus error on stacking";
    if (cfsr & CFSR_UNSTKERR)    return "bus error on unstacking";
    if (cfsr & CFSR_PRECISERR)   return "precise bus error";
    if (cfsr & CFSR_IMPRECISERR) return "imprecise bus error";
    if (cfsr & CFSR_IBUSERR)     return "instruction bus error";
    if (cfsr & CFSR_UNDEFINSTR)  return "undefined instruction";
    if (cfsr & CFSR_INVSTATE)    return "invalid EPSR state";
    if (cfsr & CFSR_INVPC)       return "invalid EXC_RETURN";
    if (cfsr & CFSR_NOCP)        return "no coprocessor";
    if (cfsr & CFSR_UNALIGNED)   return "unaligned access";
    if (cfsr & CFSR_DIVBYZERO)   return "divide by zero";
    return "escalated hard fault";
}

static void kernel_panic(uint32_t pc, uint32_t cfsr, uint32_t hfsr,
                         uint32_t ipsr) {
    uart_printf("\r\n[PANIC] fault in kernel/handler context "
                "(exc=%u) PC=0x%08x CFSR=0x%08x HFSR=0x%08x\r\n",
                ipsr, pc, cfsr, hfsr);
    uart_printf("[PANIC] reason: %s -- system halted\r\n", cfsr_reason(cfsr));
    __disable_irq();
    while (1)
        ;
}

void fault_handler_c(uint32_t *frame, uint32_t exc_return) {
    uint32_t ipsr  = __get_IPSR() & 0x1FF;
    uint32_t cfsr  = SCB_CFSR;
    uint32_t hfsr  = SCB_HFSR;
    uint32_t mmfar = SCB_MMFAR;
    uint32_t bfar  = SCB_BFAR;
    SCB_CFSR = cfsr;                 /* write-1-to-clear the sticky bits */
    SCB_HFSR = hfsr;

    tcb_t *t = current_task;
    int from_task = (exc_return & 0xC) == 0xC && t != NULL; /* thread+PSP */

    /* Only trust the stacked frame if stacking succeeded and it lies in
     * the task's usable stack (reading the guard would fault again). */
    int frame_ok = !(cfsr & (CFSR_MSTKERR | CFSR_MUNSTKERR |
                             CFSR_STKERR | CFSR_UNSTKERR));
    if (from_task) {
        uint32_t f  = (uint32_t)frame;
        uint32_t lo = (uint32_t)t->stack_limit;
        uint32_t hi = (uint32_t)&t->stack_base[STACK_SIZE];
        if (f < lo || f + 32 > hi)
            frame_ok = 0;
    }
    uint32_t pc = frame_ok ? frame[6] : 0;
    uint32_t lr = frame_ok ? frame[5] : 0;

    if (!from_task)
        kernel_panic(pc, cfsr, hfsr, ipsr);

    uint8_t type;
    if (cfsr & 0xFFu)            type = FAULT_MPU;
    else if (cfsr & 0xFF00u)     type = FAULT_BUS;
    else if (cfsr & 0xFFFF0000u) type = FAULT_USAGE;
    else                         type = FAULT_HARD;

    /* Only MemManage and BusFault can report a data address, and only
     * when the matching VALID bit is set. */
    uint32_t addr = 0;
    uint8_t  flags = frame_ok ? FREC_PC_VALID : 0;
    if (type == FAULT_MPU && (cfsr & CFSR_MMARVALID)) { addr = mmfar; flags |= FREC_ADDR_VALID; }
    if (type == FAULT_BUS && (cfsr & CFSR_BFARVALID)) { addr = bfar;  flags |= FREC_ADDR_VALID; }

    /* A MemManage inside the guard (or while stacking) is a stack overflow
     * caught by the MPU on the very first offending store. */
    uint32_t g_lo = (uint32_t)t->stack_base;
    uint32_t g_hi = (uint32_t)t->stack_limit;
    int guard_hit = type == FAULT_MPU &&
        ((cfsr & CFSR_MSTKERR) ||
         ((cfsr & CFSR_MMARVALID) && mmfar >= g_lo && mmfar < g_hi));

    /* trace EXTRA: low half of the data address, else of the PC */
    ktrace_log(type == FAULT_MPU ? EVT_MPU_FAULT : EVT_FAULT, t->id,
               (uint16_t)(((flags & FREC_ADDR_VALID) ? addr : pc) & 0xFFFF));
    record_fault(t->id, type, pc, addr, cfsr, flags);

    uart_printf("\r\n[FAULT] %s fault in task '%s' (id=%u): %s\r\n",
                fault_type_name(type), t->name, t->id, cfsr_reason(cfsr));
    if (guard_hit)
        uart_printf("[FAULT] MPU stack guard hit at 0x%08x "
                    "(guard 0x%08x-0x%08x)\r\n",
                    mmfar, g_lo, g_hi - 1);
    else if (flags & FREC_ADDR_VALID)
        uart_printf("[FAULT] PC=0x%08x addr=0x%08x CFSR=0x%08x\r\n",
                    pc, addr, cfsr);
    else if (frame_ok)   /* no data address (UsageFault etc.): show the caller */
        uart_printf("[FAULT] PC=0x%08x LR=0x%08x CFSR=0x%08x\r\n",
                    pc, lr, cfsr);
    else
        uart_printf("[FAULT] PC unknown (exception frame unreadable) "
                    "CFSR=0x%08x\r\n", cfsr);

    /* The dead context may have been unprivileged; the trampoline and
     * PendSV must not inherit that. */
    __set_CONTROL(__get_CONTROL() & ~1u);

    /* Divert the exception return onto the trampoline stack: its frame
     * resumes at a stub that just waits for PendSV.  PendSV sees
     * fault_pending, skips the save, and os_schedule recovers the task. */
    t->fault_pending = type;

    uint32_t *f = &fault_tramp_stack[16 - 8];
    for (int i = 0; i < 6; i++)
        f[i] = 0;                                   /* R0-R3, R12, LR */
    f[6] = (uint32_t)fault_park & ~1u;              /* PC             */
    f[7] = 0x01000000u;                             /* xPSR (Thumb)   */
    __set_PSP((uint32_t)f);

    trigger_pendsv();
}

/* ---- System-call argument violations ------------------------------- */

/* Called from the SVC handler (IRQs effectively blocked: SVC has the
 * highest configurable priority).  The task's stack is intact, so no
 * trampoline is needed: PendSV runs as soon as the SVC returns, skips the
 * save and os_schedule recovers the task like any other fault. */
void fault_syscall(tcb_t *t, uint32_t num, uint32_t addr, const char *why) {
    ktrace_log(EVT_FAULT, t->id, (uint16_t)num);
    record_fault(t->id, FAULT_SYSCALL, 0, addr, 0, FREC_ADDR_VALID);
    uart_printf("\r\n[FAULT] SYSCALL fault in task '%s' (id=%u): svc #%u "
                "rejected, %s (0x%08x)\r\n", t->name, t->id, num, why, addr);
    t->fault_pending = FAULT_SYSCALL;
    trigger_pendsv();
}

/* ---- Shell support ------------------------------------------------- */

void fault_dump(void) {
    if (fault_count == 0) {
        uart_puts("No faults recorded.\r\n");
        return;
    }

    uart_puts("TICK      TYPE     TID  PC          ADDR        CFSR\r\n");
    uart_puts("--------  -------  ---  ----------  ----------  ----------\r\n");

    uint32_t start = (fault_count >= FAULT_LOG_SIZE) ? fault_head : 0;
    for (uint32_t i = 0; i < fault_count; i++) {
        const fault_record_t *r = &fault_log[(start + i) % FAULT_LOG_SIZE];
        uart_printf("%-8u  %-7s  %3u  ", r->tick, fault_type_name(r->type),
                    r->task_id);
        if (r->flags & FREC_PC_VALID) uart_printf("0x%08x  ", r->pc);
        else                          uart_puts("-           ");
        if (r->flags & FREC_ADDR_VALID) uart_printf("0x%08x  ", r->addr);
        else                            uart_puts("-           ");
        uart_printf("0x%08x\r\n", r->cfsr);
    }
    uart_printf("(%u faults recorded; '-' = not reported by the CPU)\r\n", fault_count);
}

uint32_t fault_total(void) {
    return fault_count;
}
