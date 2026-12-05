/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef UART_H
#define UART_H

#include <stdarg.h>

void uart_init(void);
void uart_enable_rx_irq(void);   /* call once the scheduler is running */
void uart_putc(char c);
char uart_getc(void);            /* blocks the calling task (IRQ mode) */
int  uart_available(void);
void uart_puts(const char *s);

/* printf subset: %d %u %x %X %p %s %c %%, flags '-' and '0', width.
 * (No format attribute: uint32_t is `long` on arm-none-eabi, and %u/%lu
 * are identical here, so GCC's check would flag every call.) */
void uart_printf(const char *fmt, ...);
void uart_vprintf(const char *fmt, va_list ap);

#endif
