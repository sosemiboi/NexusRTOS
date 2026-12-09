/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef FAULT_H
#define FAULT_H

#include <stdint.h>
#include "task.h"

#define FAULT_LOG_SIZE 8

/* Fault kinds (also the value stored in tcb_t.fault_pending) */
enum {
    FAULT_NONE   = 0,
    FAULT_STKOVF = 1,   /* canary or PendSV stack-limit check   */
    FAULT_MPU    = 2,   /* MemManage (incl. MPU stack guard)    */
    FAULT_BUS    = 3,
    FAULT_USAGE  = 4,   /* undefined instr, div-by-zero, ...    */
    FAULT_HARD   = 5,
    FAULT_SYSCALL = 6,  /* bad system-call argument from a user task */
};

/* fault_record_t.flags: which fields hold real values */
#define FREC_PC_VALID    0x01u   /* stacked PC could be read */
#define FREC_ADDR_VALID  0x02u   /* addr = faulting data address */

typedef struct {
    uint32_t tick;
    uint32_t pc;
    uint32_t addr;       /* MMFAR/BFAR, or the rejected syscall pointer */
    uint32_t cfsr;
    uint8_t  task_id;
    uint8_t  type;
    uint8_t  flags;      /* FREC_* */
} fault_record_t;

void        fault_init(void);
void        fault_check_canary(uint8_t task_idx);
void        fault_recover_task(tcb_t *t);
void        fault_dump(void);
uint32_t    fault_total(void);
const char *fault_type_name(uint8_t type);

void fault_handler_c(uint32_t *frame, uint32_t exc_return);
/* From the SVC handler: reject the call and recover the task. */
void fault_syscall(tcb_t *t, uint32_t num, uint32_t addr, const char *why);

#endif
