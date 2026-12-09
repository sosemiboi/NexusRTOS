/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "ktrace.h"
#include "sysclock.h"
#include "uart.h"
#include "task.h"
#include "cortex_m3.h"

static trace_event_t trace_buf[TRACE_BUF_SIZE];
static uint32_t trace_head;
static uint32_t trace_count;

void ktrace_init(void) {
    trace_head  = 0;
    trace_count = 0;
}

/* Callable from tasks and ISRs alike. */
void ktrace_log(uint8_t type, uint8_t task_id, uint16_t extra) {
    uint32_t key = irq_save();
    trace_event_t *evt = &trace_buf[trace_head];
    evt->timestamp = os_get_ticks();
    evt->type      = type;
    evt->task_id   = task_id;
    evt->extra     = extra;
    trace_head = (trace_head + 1) % TRACE_BUF_SIZE;
    if (trace_count < TRACE_BUF_SIZE)
        trace_count++;
    irq_restore(key);
}

static const char *evt_name(uint8_t t) {
    switch (t) {
    case EVT_TASK_SWITCH:  return "SWITCH";
    case EVT_TASK_CREATE:  return "CREATE";
    case EVT_TASK_DELETE:  return "DELETE";
    case EVT_TASK_DELAY:   return "DELAY";
    case EVT_TASK_WAKE:    return "WAKE";
    case EVT_MUTEX_LOCK:   return "MTX_LOCK";
    case EVT_MUTEX_UNLOCK: return "MTX_UNLK";
    case EVT_MUTEX_BLOCK:  return "MTX_BLCK";
    case EVT_FAULT:        return "FAULT";
    case EVT_STACK_OVF:    return "STK_OVF";
    case EVT_TASK_RESTART: return "RESTART";
    case EVT_MPU_FAULT:    return "MPU_FLT";
    case EVT_TIMEOUT:      return "TIMEOUT";
    case EVT_MUTEX_RELEASE: return "MTX_RLS";
    }
    return "?";
}

static const char *task_name(uint8_t id) {
    tcb_t *t = os_task_get(id);
    return t ? t->name : "-";
}

void ktrace_dump(uint32_t max_events, uint32_t type_mask) {
    uint32_t key = irq_save();
    uint32_t total = trace_count, head = trace_head;
    irq_restore(key);

    if (total == 0) {
        uart_puts("(trace buffer empty)\r\n");
        return;
    }

    /* Walk backwards to find the oldest of the last `max_events` matches */
    uint32_t start = head, shown = 0;
    for (uint32_t i = 0; i < total && shown < max_events; i++) {
        start = (start + TRACE_BUF_SIZE - 1) % TRACE_BUF_SIZE;
        if (type_mask & (1u << trace_buf[start].type))
            shown++;
    }

    uart_puts("TICK      EVENT     TASK            EXTRA\r\n");
    uart_puts("--------  --------  --------------  -----\r\n");
    for (uint32_t i = start, n = 0; n < shown;
         i = (i + 1) % TRACE_BUF_SIZE) {
        trace_event_t e = trace_buf[i];
        if (!(type_mask & (1u << e.type)))
            continue;
        uart_printf("%-8u  %-8s  %-14s  ", e.timestamp,
                    evt_name(e.type), task_name(e.task_id));
        if (e.type == EVT_MPU_FAULT || e.type == EVT_FAULT)
            uart_printf("0x%04x\r\n", e.extra);          /* address bits */
        else if (e.type == EVT_MUTEX_RELEASE && e.extra == 0xFF)
            uart_puts("-\r\n");                          /* no waiter took it */
        else
            uart_printf("%u\r\n", e.extra);
        n++;
    }
    uart_printf("(%u events buffered, showing %u)\r\n", total, shown);
}

void ktrace_clear(void) {
    uint32_t key = irq_save();
    trace_head  = 0;
    trace_count = 0;
    irq_restore(key);
}
