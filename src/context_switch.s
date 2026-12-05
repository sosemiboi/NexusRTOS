/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

/*
 * context_switch.s -- PendSV and fault entry for Cortex-M3
 *
 * On exception entry the hardware pushes {R0-R3, R12, LR, PC, xPSR}
 * onto the *process* stack (PSP).  We manually save/restore R4-R11.
 *
 * TCB offsets used here (asserted in task.c):
 *   +0  stack_ptr      saved PSP
 *   +4  stack_limit    lowest legal SP (top of the MPU guard)
 *   +8  fault_pending  non-zero => context is dead, do not save it
 */

    .syntax unified
    .thumb
    .cpu    cortex-m3

    .equ    TCB_SP,     0
    .equ    TCB_LIMIT,  4
    .equ    TCB_FAULT,  8
    .equ    FAULT_STKOVF, 1

    .extern current_task
    .extern os_schedule
    .extern fault_handler_c

/* -------------------------------------------------------------------- */
    .global PendSV_Handler
    .type   PendSV_Handler, %function
PendSV_Handler:
    CPSID   I

    MRS     R0, PSP
    CBZ     R0, .Lswitch            /* first switch: nothing to save     */

    LDR     R1, =current_task
    LDR     R1, [R1]                /* R1 = current tcb                  */

    LDRB    R2, [R1, #TCB_FAULT]
    CBNZ    R2, .Lswitch            /* dead context: never save it       */

    /* Software stack check (FreeRTOS "method 1"): the R4-R11 save must
     * not cross into the guard.  Catches overflow at every switch even
     * when the MPU is unavailable. */
    LDR     R2, [R1, #TCB_LIMIT]
    SUB     R3, R0, #32
    CMP     R3, R2
    BLO     .Loverflow

    STMDB   R0!, {R4-R11}
    STR     R0, [R1, #TCB_SP]
    B       .Lswitch

.Loverflow:
    MOVS    R2, #FAULT_STKOVF
    STRB    R2, [R1, #TCB_FAULT]

.Lswitch:
    PUSH    {R3, LR}                /* keep MSP 8-byte aligned (AAPCS)   */
    BL      os_schedule
    POP     {R3, LR}

    LDR     R1, =current_task
    LDR     R1, [R1]
    LDR     R0, [R1, #TCB_SP]

    LDMIA   R0!, {R4-R11}
    MSR     PSP, R0

    ORR     LR, LR, #0x04           /* return to thread mode on PSP      */
    CPSIE   I
    BX      LR

    .size PendSV_Handler, . - PendSV_Handler

/* -------------------------------------------------------------------- */
/* HardFault, MemManage, BusFault and UsageFault all share one entry:
 * pass the stacked frame (MSP or PSP) and EXC_RETURN to C.            */
    .global Fault_Handler
    .type   Fault_Handler, %function
Fault_Handler:
    TST     LR, #4
    ITE     EQ
    MRSEQ   R0, MSP
    MRSNE   R0, PSP
    MOV     R1, LR
    B       fault_handler_c

    .size Fault_Handler, . - Fault_Handler
