/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include <stdint.h>
#include "cortex_m3.h"
#include "uart.h"

/* Symbols from linker script */
extern uint32_t _estack;
extern uint32_t _sidata, _sdata, _edata;
extern uint32_t _sbss, _ebss;

extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);

/* All four fault vectors share one entry (context_switch.s). */
extern void Fault_Handler(void);

/* Weak aliases -- override in kernel code */
void NMI_Handler       (void) __attribute__((weak, alias("Default_Handler")));
void SVC_Handler       (void) __attribute__((weak, alias("Default_Handler")));
void DebugMon_Handler  (void) __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler    (void) __attribute__((weak, alias("Default_Handler")));
void SysTick_Handler   (void) __attribute__((weak, alias("Default_Handler")));
void UART0_Handler     (void) __attribute__((weak, alias("Default_Handler")));

#define D Default_Handler

/* ---- Vector table (16 system + 43 LM3S6965 IRQs) ------------------- */
__attribute__((section(".isr_vector"), used))
void (* const vector_table[])(void) = {
    (void (*)(void))((uint32_t)&_estack),   /*  0  Initial SP          */
    Reset_Handler,                          /*  1  Reset               */
    NMI_Handler,                            /*  2  NMI                 */
    Fault_Handler,                          /*  3  HardFault           */
    Fault_Handler,                          /*  4  MemManage (MPU)     */
    Fault_Handler,                          /*  5  BusFault            */
    Fault_Handler,                          /*  6  UsageFault          */
    0, 0, 0, 0,                             /*  7-10 Reserved          */
    SVC_Handler,                            /* 11  SVCall              */
    DebugMon_Handler,                       /* 12  Debug monitor       */
    0,                                      /* 13  Reserved            */
    PendSV_Handler,                         /* 14  PendSV              */
    SysTick_Handler,                        /* 15  SysTick             */
    /* IRQ 0-4: GPIO A-E */
    D, D, D, D, D,
    UART0_Handler,                          /* IRQ 5  UART0            */
    /* IRQ 6-42 */
    D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D, D, D, D, D, D,
    D, D, D, D, D, D, D,
};

#undef D

/*
 * Run the core at 50 MHz from the PLL (8 MHz crystal, 400 MHz PLL / 2 /
 * SYSDIV 4) -- the frequency CPU_FREQ_HZ, SysTick and the UART divisor all
 * assume.  Out of reset the part runs from the raw oscillator, so every
 * "1 ms" tick was really several milliseconds long.
 */
static void clock_init(void) {
    const uint32_t BYPASS = 1u << 11, USESYSDIV = 1u << 22,
                   PWRDN  = 1u << 13, MOSCDIS = 1u << 0,
                   XTAL_MASK = 0xFu << 6, XTAL_8MHZ = 0xEu << 6,
                   OSCSRC_MASK = 0x3u << 4,
                   SYSDIV_MASK = 0xFu << 23, SYSDIV_4 = 0x3u << 23;

    uint32_t rcc = SYSCTL_RCC;
    rcc |= BYPASS;                       /* run from OSC while PLL locks */
    rcc &= ~USESYSDIV;
    SYSCTL_RCC = rcc;

    rcc &= ~(XTAL_MASK | OSCSRC_MASK | PWRDN | MOSCDIS);
    rcc |= XTAL_8MHZ;
    SYSCTL_RCC = rcc;

    rcc = (rcc & ~SYSDIV_MASK) | SYSDIV_4 | USESYSDIV;
    SYSCTL_RCC = rcc;

    for (uint32_t i = 0; i < 100000u; i++)      /* PLL lock (PLLLRIS) */
        if (SYSCTL_RIS & (1u << 6))
            break;

    rcc &= ~BYPASS;                      /* switch to the PLL */
    SYSCTL_RCC = rcc;
}

/* ---- Reset handler ------------------------------------------------- */
void Reset_Handler(void) {
    uint32_t *src = &_sidata;
    uint32_t *dst = &_sdata;
    while (dst < &_edata)
        *dst++ = *src++;

    dst = &_sbss;
    while (dst < &_ebss)
        *dst++ = 0;

    clock_init();
    main();

    while (1)
        ;
}

void Default_Handler(void) {
    uart_printf("\r\n[PANIC] unhandled exception %u -- halted\r\n",
                (unsigned)(__get_IPSR() & 0x1FF));
    __disable_irq();
    while (1)
        ;
}
