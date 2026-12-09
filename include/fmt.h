/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * printf-style formatter with a pluggable output sink.  It uses no global
 * state, so it runs unchanged in the kernel (sink = UART) and in
 * unprivileged tasks (sink = a stack buffer flushed with SYS_WRITE).
 *
 * Supports %d %u %x %X %p %s %c %%, field width, and the '-' / '0' flags.
 */

#ifndef FMT_H
#define FMT_H

#include <stdarg.h>

typedef void (*fmt_sink_t)(char c, void *ctx);

void fmt_vformat(fmt_sink_t out, void *ctx, const char *fmt, va_list ap);

#endif
