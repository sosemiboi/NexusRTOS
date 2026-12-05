/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "fmt.h"
#include <stdint.h>
#include <stddef.h>

static void put_str(fmt_sink_t out, void *ctx, const char *s) {
    while (*s)
        out(*s++, ctx);
}

static void pad(fmt_sink_t out, void *ctx, char c, int n) {
    while (n-- > 0)
        out(c, ctx);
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

void fmt_vformat(fmt_sink_t out, void *ctx, const char *fmt, va_list ap) {
    while (*fmt) {
        if (*fmt != '%') {
            out(*fmt++, ctx);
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
            put_str(out, ctx, "0x");
            len = utoa_rev(buf, (uint32_t)va_arg(ap, void *), 16, 0);
            zero = 1; width = 8; left = 0;
            break;
        case 's':
            str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            break;
        case 'c':
            buf[0] = (char)va_arg(ap, int);
            len = 1;
            break;
        default:                          /* "%%" or unknown */
            out('%', ctx);
            if (conv != '%') out(conv, ctx);
            continue;
        }

        if (str) {
            int slen = 0;
            while (str[slen]) slen++;
            if (!left) pad(out, ctx, ' ', width - slen);
            put_str(out, ctx, str);
            if (left) pad(out, ctx, ' ', width - slen);
            continue;
        }

        if (conv == 'c') {
            if (!left) pad(out, ctx, ' ', width - 1);
            out(buf[0], ctx);
            if (left) pad(out, ctx, ' ', width - 1);
            continue;
        }

        int total = len + neg;
        if (left) {
            if (neg) out('-', ctx);
            while (len--) out(buf[len], ctx);
            pad(out, ctx, ' ', width - total);
        } else if (zero) {
            if (neg) out('-', ctx);
            pad(out, ctx, '0', width - total);
            while (len--) out(buf[len], ctx);
        } else {
            pad(out, ctx, ' ', width - total);
            if (neg) out('-', ctx);
            while (len--) out(buf[len], ctx);
        }
    }
}
