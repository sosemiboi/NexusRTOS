/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "uart.h"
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

/* ---- printf subset ------------------------------------------------- */

static void pad(char c, int n) {
    while (n-- > 0)
        uart_putc(c);
}

static int utoa_rev(char *buf, uint32_t v, uint32_t base, int upper) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    do {
        buf[n++] = digits[v % base];
        v /= base;
    } while (v);
    return n;
}

void uart_vprintf(const char *fmt, va_list ap) {
    while (*fmt) {
        if (*fmt != '%') {
            uart_putc(*fmt++);
            continue;
        }
        fmt++;

        int left = 0, zero = 0, width = 0;
        for (;; fmt++) {
            if (*fmt == '-')      left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l')
            fmt++;                        /* long == int on Cortex-M3 */

        char conv = *fmt;
        if (conv == '\0')
            break;
        fmt++;

        char buf[12];
        int  len = 0, neg = 0;
        const char *str = NULL;

        switch (conv) {
        case 'd': {
            int32_t v = va_arg(ap, int);
            uint32_t u = (uint32_t)v;
            if (v < 0) { neg = 1; u = 0u - u; }
            len = utoa_rev(buf, u, 10, 0);
            break;
        }
        case 'u': len = utoa_rev(buf, va_arg(ap, unsigned), 10, 0); break;
        case 'x': len = utoa_rev(buf, va_arg(ap, unsigned), 16, 0); break;
        case 'X': len = utoa_rev(buf, va_arg(ap, unsigned), 16, 1); break;
        case 'p':
            uart_puts("0x");
            len = utoa_rev(buf, (uint32_t)va_arg(ap, void *), 16, 0);
            zero = 1; width = 8; left = 0;
            break;
        case 's':
            str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            break;
        case 'c':
            buf[0] = (char)va_arg(ap, int);
            str = NULL; len = 1;
            break;
        default:                          /* "%%" or unknown */
            uart_putc('%');
            if (conv != '%') uart_putc(conv);
            continue;
        }

        if (str) {
            int slen = 0;
            while (str[slen]) slen++;
            if (!left) pad(' ', width - slen);
            uart_puts(str);
            if (left) pad(' ', width - slen);
            continue;
        }

        int total = len + neg;
        if (conv == 'c') {
            if (!left) pad(' ', width - 1);
            uart_putc(buf[0]);
            if (left) pad(' ', width - 1);
            continue;
        }
        if (left) {
            if (neg) uart_putc('-');
            while (len--) uart_putc(buf[len]);
            pad(' ', width - total);
        } else if (zero) {
            if (neg) uart_putc('-');
            pad('0', width - total);
            while (len--) uart_putc(buf[len]);
        } else {
            pad(' ', width - total);
            if (neg) uart_putc('-');
            while (len--) uart_putc(buf[len]);
        }
    }
}

void uart_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    uart_vprintf(fmt, ap);
    va_end(ap);
}
