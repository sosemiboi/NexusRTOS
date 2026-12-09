/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef CORTEX_M3_H
#define CORTEX_M3_H

#include <stdint.h>

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define REG8(addr)  (*(volatile uint8_t  *)(addr))

/* ---- SysTick ---- */
#define SYST_CSR   REG32(0xE000E010)
#define SYST_RVR   REG32(0xE000E014)
#define SYST_CVR   REG32(0xE000E018)

#define SYST_CSR_ENABLE     (1u << 0)
#define SYST_CSR_TICKINT    (1u << 1)
#define SYST_CSR_CLKSOURCE  (1u << 2)

/* ---- SCB ---- */
#define SCB_ICSR   REG32(0xE000ED04)
#define SCB_AIRCR  REG32(0xE000ED0C)
#define SCB_CCR    REG32(0xE000ED14)
#define SCB_SHPR3  REG32(0xE000ED20)
#define SCB_SHCSR  REG32(0xE000ED24)
#define SCB_CFSR   REG32(0xE000ED28)
#define SCB_HFSR   REG32(0xE000ED2C)
#define SCB_MMFAR  REG32(0xE000ED34)
#define SCB_BFAR   REG32(0xE000ED38)

#define SCB_ICSR_PENDSVSET  (1u << 28)
#define SCB_ICSR_PENDSVCLR  (1u << 27)
#define SCB_ICSR_PENDSTSET  (1u << 26)

#define SCB_AIRCR_RESET     0x05FA0004u      /* VECTKEY | SYSRESETREQ */
#define SCB_CCR_DIV_0_TRP   (1u << 4)

#define SCB_SHCSR_MEMFAULTENA (1u << 16)
#define SCB_SHCSR_BUSFAULTENA (1u << 17)
#define SCB_SHCSR_USGFAULTENA (1u << 18)

/* CFSR bits (MMFSR | BFSR | UFSR) */
#define CFSR_IACCVIOL    (1u << 0)
#define CFSR_DACCVIOL    (1u << 1)
#define CFSR_MUNSTKERR   (1u << 3)
#define CFSR_MSTKERR     (1u << 4)
#define CFSR_MMARVALID   (1u << 7)
#define CFSR_IBUSERR     (1u << 8)
#define CFSR_PRECISERR   (1u << 9)
#define CFSR_IMPRECISERR (1u << 10)
#define CFSR_UNSTKERR    (1u << 11)
#define CFSR_STKERR      (1u << 12)
#define CFSR_BFARVALID   (1u << 15)
#define CFSR_UNDEFINSTR  (1u << 16)
#define CFSR_INVSTATE    (1u << 17)
#define CFSR_INVPC       (1u << 18)
#define CFSR_NOCP        (1u << 19)
#define CFSR_UNALIGNED   (1u << 24)
#define CFSR_DIVBYZERO   (1u << 25)

/* ---- MPU (PMSAv7) ---- */
#define MPU_TYPE   REG32(0xE000ED90)
#define MPU_CTRL   REG32(0xE000ED94)
#define MPU_RNR    REG32(0xE000ED98)
#define MPU_RBAR   REG32(0xE000ED9C)
#define MPU_RASR   REG32(0xE000EDA0)

#define MPU_CTRL_ENABLE     (1u << 0)
#define MPU_CTRL_HFNMIENA   (1u << 1)
#define MPU_CTRL_PRIVDEFENA (1u << 2)

/* ---- NVIC ---- */
#define NVIC_ISER0          REG32(0xE000E100)
#define NVIC_IPR_BYTE(irq)  REG8(0xE000E400 + (irq))

#define IRQ_UART0           5

/* ---- UART0 (LM3S6965, PL011-compatible) ---- */
#define UART0_BASE   0x4000C000
#define UART0_DR     REG32(UART0_BASE + 0x000)
#define UART0_FR     REG32(UART0_BASE + 0x018)
#define UART0_IBRD   REG32(UART0_BASE + 0x024)
#define UART0_FBRD   REG32(UART0_BASE + 0x028)
#define UART0_LCRH   REG32(UART0_BASE + 0x02C)
#define UART0_CTL    REG32(UART0_BASE + 0x030)
#define UART0_IM     REG32(UART0_BASE + 0x038)
#define UART0_MIS    REG32(UART0_BASE + 0x040)
#define UART0_ICR    REG32(UART0_BASE + 0x044)

#define UART_FR_RXFE (1u << 4)  /* RX FIFO empty */
#define UART_FR_TXFF (1u << 5)  /* TX FIFO full  */
#define UART_INT_RX  (1u << 4)
#define UART_INT_RT  (1u << 6)

/* ---- System Control ---- */
#define SYSCTL_RIS   REG32(0x400FE050)
#define SYSCTL_RCC   REG32(0x400FE060)
#define SYSCTL_RCGC1 REG32(0x400FE104)
#define SYSCTL_RCGC2 REG32(0x400FE108)

/* ---- Intrinsics ---- */

static inline void __disable_irq(void) {
    __asm volatile ("cpsid i" ::: "memory");
}

static inline void __enable_irq(void) {
    __asm volatile ("cpsie i" ::: "memory");
}

/*
 * Nestable critical section: save PRIMASK, mask IRQs, later restore the
 * saved value.  Safe from both thread mode and ISRs (unlike a bare
 * disable/enable pair, which re-enables IRQs inside an outer section).
 */
static inline uint32_t irq_save(void) {
    uint32_t primask;
    __asm volatile ("mrs %0, primask\n\tcpsid i" : "=r"(primask) :: "memory");
    return primask;
}

static inline void irq_restore(uint32_t primask) {
    __asm volatile ("msr primask, %0" :: "r"(primask) : "memory");
}

static inline void __set_PSP(uint32_t val) {
    __asm volatile ("MSR psp, %0" :: "r"(val) : "memory");
}

static inline uint32_t __get_PSP(void) {
    uint32_t val;
    __asm volatile ("MRS %0, psp" : "=r"(val));
    return val;
}

/* CONTROL.nPRIV (bit 0): 1 = thread mode runs unprivileged. */
static inline uint32_t __get_CONTROL(void) {
    uint32_t val;
    __asm volatile ("MRS %0, control" : "=r"(val));
    return val;
}

static inline void __set_CONTROL(uint32_t val) {
    __asm volatile ("MSR control, %0\n\tisb" :: "r"(val) : "memory");
}

static inline uint32_t __get_IPSR(void) {
    uint32_t val;
    __asm volatile ("MRS %0, ipsr" : "=r"(val));
    return val;
}

static inline void __ISB(void) {
    __asm volatile ("isb" ::: "memory");
}

static inline void __DSB(void) {
    __asm volatile ("dsb" ::: "memory");
}

static inline void __WFI(void) {
    __asm volatile ("wfi");
}

/*
 * Request a context switch.  ICSR is write-1-to-set, so write the bit
 * directly (a read-modify-write could re-pend a SysTick).  DSB+ISB make
 * the pend architecturally visible before the next instruction, so a
 * blocking call cannot run on past this point with the switch deferred.
 */
static inline void trigger_pendsv(void) {
    SCB_ICSR = SCB_ICSR_PENDSVSET;
    __DSB();
    __ISB();
}

#endif
