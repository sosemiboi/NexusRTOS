/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#ifndef KTRACE_H
#define KTRACE_H

#include <stdint.h>
#include "os_config.h"

typedef enum {
    EVT_TASK_SWITCH  = 0,
    EVT_TASK_CREATE  = 1,
    EVT_TASK_DELETE  = 2,
    EVT_TASK_DELAY   = 3,
    EVT_TASK_WAKE    = 4,
    EVT_MUTEX_LOCK   = 5,
    EVT_MUTEX_UNLOCK = 6,
    EVT_MUTEX_BLOCK  = 7,
    EVT_FAULT        = 8,
    EVT_STACK_OVF    = 9,
    EVT_TASK_RESTART = 10,
    EVT_MPU_FAULT    = 11,
    EVT_TIMEOUT      = 12,
    EVT_MUTEX_RELEASE = 13,   /* held mutex freed by fault/delete */
} trace_evt_t;

typedef struct {
    uint32_t timestamp;
    uint8_t  type;
    uint8_t  task_id;
    uint16_t extra;
} trace_event_t;

void ktrace_init(void);
void ktrace_log(uint8_t type, uint8_t task_id, uint16_t extra);
#define TRACE_ALL     0xFFFFFFFFu
#define TRACE_FAULTS  ((1u << EVT_FAULT) | (1u << EVT_STACK_OVF) | \
                       (1u << EVT_TASK_RESTART) | (1u << EVT_MPU_FAULT) | \
                       (1u << EVT_TASK_DELETE) | (1u << EVT_MUTEX_RELEASE))

void ktrace_dump(uint32_t max_events, uint32_t type_mask);
void ktrace_clear(void);

#endif
