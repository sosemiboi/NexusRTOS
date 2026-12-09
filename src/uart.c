/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "uart.h"
#include "fmt.h"
#include "cortex_m3.h"
#include "semaphore.h"
#include <stddef.h>
#include <stdint.h>

/* ---- RX ring buffer, filled by the UART0 interrupt ----------------- */
#define RX_BUF_SIZE 64u          /* power of two */

static volatile uint8_t  rx_buf[RX_BUF_SIZE];
static volatile uint32_t rx_head, rx_tail;
static semaphore_t       rx_sem;
static volatile uint8_t  rx_irq_mode;

void uart_init(void) {
    SYSCTL_RCGC1 |= (1u << 0);   /* UART0 clock */
    SYSCTL_RCGC2 |= (1u << 0);   /* GPIOA clock */
    for (volatile int d = 0; d < 3; d++)
        ;                         /* let the clocks settle */

    UART0_CTL &= ~(1u << 0);

    /* 115200 baud @ 50 MHz: 50e6 / (16 * 115200) = 27.1267 */
    UART0_IBRD = 27;
    UART0_FBRD = 8;               /* round(0.1267 * 64) */

    UART0_LCRH = (0x3u << 5) | (1u << 4);         /* 8-N-1, FIFOs on */
    UART0_IM   = 0;
    UART0_CTL  = (1u << 0) | (1u << 8) | (1u << 9); /* UARTEN, TXE, RXE */
}

void uart_enable_rx_irq(void) {
    sem_init(&rx_sem, 0);
    rx_head = rx_tail = 0;
    UART0_ICR = 0x7FFu;
    UART0_IM  = UART_INT_RX | UART_INT_RT;
    /* Same (lowest) priority as SysTick/PendSV: the ISR touches the ready
     * queue, so it must never preempt the scheduler mid-update. */
    NVIC_IPR_BYTE(IRQ_UART0) = 0xE0;
    NVIC_ISER0 = (1u << IRQ_UART0);
    rx_irq_mode = 1;
}

void UART0_Handler(void) {
    while (!(UART0_FR & UART_FR_RXFE)) {
        uint8_t  c    = (uint8_t)(UART0_DR & 0xFF);
        uint32_t next = (rx_head + 1) & (RX_BUF_SIZE - 1);
        if (next != rx_tail) {            /* drop on overflow */
            rx_buf[rx_head] = c;
            rx_head = next;
            sem_post(&rx_sem);
        }
    }
    UART0_ICR = UART_INT_RX | UART_INT_RT;
}

void uart_putc(char c) {
    while (UART0_FR & UART_FR_TXFF)
        ;
    UART0_DR = (uint32_t)(uint8_t)c;
}

char uart_getc(void) {
    if (rx_irq_mode) {
        sem_wait(&rx_sem);                /* sleeps: no busy-polling */
        uint8_t c = rx_buf[rx_tail];
        rx_tail = (rx_tail + 1) & (RX_BUF_SIZE - 1);
        return (char)c;
    }
    while (UART0_FR & UART_FR_RXFE)
        ;
    return (char)(UART0_DR & 0xFF);
}

int uart_available(void) {
    if (rx_irq_mode)
        return rx_head != rx_tail;
    return !(UART0_FR & UART_FR_RXFE);
}

void uart_puts(const char *s) {
    while (*s)
        uart_putc(*s++);
}

/* ---- printf (formatter shared with user tasks, see fmt.c) -------- */

static void uart_sink(char c, void *ctx) {
    (void)ctx;
    uart_putc(c);
}

void uart_vprintf(const char *fmt, va_list ap) {
    fmt_vformat(uart_sink, NULL, fmt, ap);
}

void uart_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uart_vprintf(fmt, ap);
    va_end(ap);
}
