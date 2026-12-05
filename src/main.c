/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "os_config.h"
#include "cortex_m3.h"
#include "scheduler.h"
#include "task.h"
#include "uart.h"
#include "shell.h"
#include "mutex.h"
#include "semaphore.h"
#include "msgqueue.h"
#include "heap.h"
#include "sysclock.h"
#include "mpu.h"
#include <stddef.h>

/* ---- Shared resources for the demo --------------------------------- */
static mutex_t     print_mutex;
static msgqueue_t  demo_mq;
static uint8_t     mq_buf[MQ_MAX_MSGS * MQ_MSG_SIZE];
mutex_t            demo_lock;          /* used by the shell's `ipc` test */
volatile uint8_t   stress_peak_prio;

/* ---- Demo tasks ---------------------------------------------------- */

static void heartbeat_task(void *arg) {
    (void)arg;
    uint32_t count = 0;
    while (1) {
        mutex_lock(&print_mutex);
        uart_printf("[heartbeat] tick %u\r\n", count++);
        mutex_unlock(&print_mutex);
        os_task_delay(1000);
    }
}

static void producer_task(void *arg) {
    (void)arg;
    uint32_t seq = 0;
    while (1) {
        char msg[MQ_MSG_SIZE];
        int i = 0;
        const char *tag = "msg#";
        while (*tag) msg[i++] = *tag++;
        char num[12];
        int  n = 0;
        uint32_t v = seq;
        if (v == 0) num[n++] = '0';
        else while (v) { num[n++] = (char)('0' + (v % 10)); v /= 10; }
        while (n--) msg[i++] = num[n];
        msg[i] = '\0';

        mq_send(&demo_mq, msg);

        mutex_lock(&print_mutex);
        uart_printf("[producer ] sent: %s\r\n", msg);
        mutex_unlock(&print_mutex);

        seq++;
        os_task_delay(800);
    }
}

static void consumer_task(void *arg) {
    (void)arg;
    while (1) {
        char msg[MQ_MSG_SIZE];
        mq_recv(&demo_mq, msg);

        mutex_lock(&print_mutex);
        uart_printf("[consumer ] recv: %s\r\n", msg);
        mutex_unlock(&print_mutex);

        os_task_delay(1200);
    }
}

static void stats_task(void *arg) {
    (void)arg;
    while (1) {
        os_task_delay(5000);
        mutex_lock(&print_mutex);
        uart_printf("[stats    ] tasks=%u  heap=%u/%u  ticks=%u\r\n",
                    os_task_count(), os_heap_used(), (unsigned)HEAP_SIZE,
                    os_get_ticks());
        mutex_unlock(&print_mutex);
    }
}

/*
 * A realistic overflow: unbounded recursion with small frames.  Each frame
 * is well under the 32-byte guard, so the first store past the end of the
 * stack lands in the guard and the MPU stops it before any neighbouring
 * memory is touched.  (A single frame larger than the guard could step
 * over it -- see README "Limitations".)
 */
static uint32_t __attribute__((noinline)) recurse(uint32_t depth) {
    volatile uint32_t pad[3];
    pad[0] = depth;
    if (depth == 0xFFFFFFFFu)       /* never true; defeats -Winfinite-recursion */
        return pad[0];
    return recurse(depth + 1) + pad[0];
}

static void stress_task(void *arg) {
    (void)arg;
    tcb_t *self = os_get_current_task();

    mutex_lock(&print_mutex);
    uart_printf("[stress   ] online (restarts=%u)\r\n", self->fault_count);
    mutex_unlock(&print_mutex);

    while (1) {
        switch (shell_get_crash_trigger()) {
        case CRASH_STACK:
            (void)recurse(0);
            break;
        case CRASH_UDF:
            __asm volatile ("udf #0");
            break;
        case CRASH_DIV0: {
            volatile int zero = 0;
            volatile int r = 100 / zero;
            (void)r;
            break;
        }
        case CRASH_LOCK:
            /* Die while holding the lock every printing task needs.  The
             * fault manager must free it, or the system deadlocks. */
            mutex_lock(&print_mutex);
            __asm volatile ("udf #0");
            break;
        case STRESS_HOLD:
            /* Hold demo_lock for 300 ms and record the highest priority
             * we get boosted to while the shell waits for it. */
            mutex_lock(&demo_lock);
            for (int i = 0; i < 30; i++) {
                if (self->priority > stress_peak_prio)
                    stress_peak_prio = self->priority;
                os_task_delay(10);
            }
            mutex_unlock(&demo_lock);
            break;
        default:
            break;
        }
        os_task_delay(100);
    }
}

/* ---- Entry point --------------------------------------------------- */

int main(void) {
    uart_init();
    uart_puts("\r\n");
    uart_puts("  _   _                     ____  _____ ___  ____  \r\n");
    uart_puts(" | \\ | | _____  ___   _ ___|  _ \\|_   _/ _ \\/ ___| \r\n");
    uart_puts(" |  \\| |/ _ \\ \\/ / | | / __| |_) | | || | | \\___ \\ \r\n");
    uart_puts(" | |\\  |  __/>  <| |_| \\__ \\  _ <  | || |_| |___) |\r\n");
    uart_puts(" |_| \\_|\\___/_/\\_\\\\__,_|___/_| \\_\\ |_| \\___/|____/ \r\n");
    uart_puts("\r\n");
    uart_printf(" v%s | ARM Cortex-M3 @ 50 MHz | MIT License\r\n",
                NEXUS_VERSION_STR);
    uart_puts(" -----------------------------------------------\r\n\r\n");
    uart_puts(" Initializing kernel...\r\n");
    os_init();

    mutex_init(&print_mutex);
    mutex_init(&demo_lock);
    mq_init(&demo_mq, mq_buf, MQ_MSG_SIZE, MQ_MAX_MSGS);

    os_task_create(heartbeat_task, NULL, 2, "heartbeat");
    os_task_create(producer_task,  NULL, 3, "producer");
    os_task_create(consumer_task,  NULL, 3, "consumer");
    os_task_create(stats_task,     NULL, 1, "stats");
    os_task_create(shell_task,     NULL, 4, "shell");

    int stress_id = os_task_create(stress_task, NULL, 1, "stress");
    if (stress_id >= 0)
        task_pool[stress_id].restartable = 1;

    uart_printf(" %u tasks created. Starting scheduler...\r\n",
                os_task_count());
    uart_puts(" [KTrace] Kernel event tracer active\r\n");
    uart_printf(" [Fault]  %s + PendSV stack-limit + canary sweep\r\n",
                mpu_available() ? "MPU stack guards" : "(no MPU)");
    uart_puts("\r\n");

    os_start();

    return 0;
}
