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
 *   +9  unpriv         1 => thread mode runs unprivileged (CONTROL.nPRIV)
 */

    .syntax unified
    .thumb
    .cpu    cortex-m3

    .equ    TCB_SP,     0
    .equ    TCB_LIMIT,  4
    .equ    TCB_FAULT,  8
    .equ    TCB_UNPRIV, 9
    .equ    FAULT_STKOVF, 1

    .extern current_task
    .extern os_schedule
    .extern fault_handler_c
    .extern svc_dispatch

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

    LDRB    R2, [R1, #TCB_UNPRIV]   /* privilege of the incoming task    */
    MRS     R3, CONTROL
    BIC     R3, R3, #1
    ORR     R3, R3, R2
    MSR     CONTROL, R3             /* takes effect on return to thread  */
    ISB

    ORR     LR, LR, #0x04           /* return to thread mode on PSP      */
    CPSIE   I
    BX      LR

    .size PendSV_Handler, . - PendSV_Handler

/* -------------------------------------------------------------------- */
/* SVCall: the only way an unprivileged task enters the kernel.  Pass the
 * stacked frame (args in R0-R3, return value written back to R0).      */
    .global SVC_Handler
    .type   SVC_Handler, %function
SVC_Handler:
    TST     LR, #4
    ITE     EQ
    MRSEQ   R0, MSP
    MRSNE   R0, PSP
    B       svc_dispatch

    .size SVC_Handler, . - SVC_Handler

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
