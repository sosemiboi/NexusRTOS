/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 *
 * Demo application.  The shell (and idle) run privileged; every other task
 * runs unprivileged: the MPU limits it to its own stack plus read-only
 * flash, and it reaches the kernel only through sys_* calls (syscall.h).
 * The kernel objects the tasks share are declared KOBJ_* so the syscall
 * layer can verify every pointer a task passes in.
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
#include "syscall.h"
#include "mpu.h"
#include <stddef.h>

/* ---- Shared kernel objects ----------------------------------------- */
KOBJ_MUTEX static mutex_t print_mutex;
KOBJ_MUTEX mutex_t        demo_lock;     /* used by the shell's `ipc` test */
KOBJ_MQ    static msgqueue_t demo_mq;
KOBJ_MQ    msgqueue_t     stress_ctl;    /* shell -> stress commands      */

/* Queue storage is kernel memory too: tasks never see it, the kernel
 * copies messages in and out of their stacks. */
static uint8_t  mq_buf[MQ_MAX_MSGS * MQ_MSG_SIZE];
static uint32_t ctl_buf[4];

/* ---- Demo tasks (all unprivileged) --------------------------------- */

static void heartbeat_task(void *arg) {
    (void)arg;
    uint32_t count = 0;
    while (1) {
        sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
        sys_printf("[heartbeat] tick %u\r\n", count++);
        sys_mutex_unlock(&print_mutex);
        sys_delay(1000);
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

        sys_mq_send(&demo_mq, msg, OS_WAIT_FOREVER);

        sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
        sys_printf("[producer ] sent: %s\r\n", msg);
        sys_mutex_unlock(&print_mutex);

        seq++;
        sys_delay(800);
    }
}

static void consumer_task(void *arg) {
    (void)arg;
    while (1) {
        char msg[MQ_MSG_SIZE];
        sys_mq_recv(&demo_mq, msg, OS_WAIT_FOREVER);

        sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
        sys_printf("[consumer ] recv: %s\r\n", msg);
        sys_mutex_unlock(&print_mutex);

        sys_delay(1200);
    }
}

static void stats_task(void *arg) {
    (void)arg;
    while (1) {
        sys_delay(5000);
        sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
        sys_printf("[stats    ] tasks=%u  heap=%u/%u  ticks=%u\r\n",
                   sys_stat(STAT_TASKS), sys_stat(STAT_HEAP_USED),
                   (unsigned)HEAP_SIZE, sys_stat(STAT_TICKS));
        sys_mutex_unlock(&print_mutex);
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

/* Sleeps on its command queue; the shell's `crash` and `ipc` commands
 * tell it to misbehave in one of several ways. */
static void stress_task(void *arg) {
    (void)arg;
    sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
    sys_printf("[stress   ] online (restarts=%u)\r\n",
               sys_stat(STAT_SELF_FAULTS));
    sys_mutex_unlock(&print_mutex);

    while (1) {
        uint32_t cmd;
        if (sys_mq_recv(&stress_ctl, &cmd, OS_WAIT_FOREVER) != OS_OK)
            continue;

        switch (cmd) {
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
            sys_mutex_lock(&print_mutex, OS_WAIT_FOREVER);
            __asm volatile ("udf #0");
            break;
        case CRASH_WILD:
            /* Stray pointer into kernel memory: overwrite the owner field
             * of a mutex.  A privileged task would corrupt the kernel. */
            *(tcb_t * volatile *)&print_mutex.owner = (tcb_t *)0xBADC0DEu;
            break;
        case CRASH_PERIPH:
            /* Drive the UART directly instead of through the kernel. */
            UART0_DR = '!';
            break;
        case CRASH_SVC:
            /* Ask the kernel to print kernel memory on our behalf. */
            (void)sys_write((const char *)&print_mutex, sizeof(mutex_t));
            break;
        case STRESS_HOLD:
            /* Hold demo_lock for 300 ms while the shell waits for it. */
            sys_mutex_lock(&demo_lock, OS_WAIT_FOREVER);
            sys_delay(300);
            sys_mutex_unlock(&demo_lock);
            break;
        default:
            break;
        }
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
    mq_init(&stress_ctl, ctl_buf, sizeof(uint32_t), 4);

    os_task_create_user(heartbeat_task, NULL, 2, "heartbeat");
    os_task_create_user(producer_task,  NULL, 3, "producer");
    os_task_create_user(consumer_task,  NULL, 3, "consumer");
    os_task_create_user(stats_task,     NULL, 1, "stats");
    os_task_create(shell_task,          NULL, 4, "shell");

    int stress_id = os_task_create_user(stress_task, NULL, 1, "stress");
    if (stress_id >= 0)
        task_pool[stress_id].restartable = 1;

    uart_printf(" %u tasks created. Starting scheduler...\r\n",
                os_task_count());
    uart_puts(" [KTrace] Kernel event tracer active\r\n");
    uart_printf(" [Fault]  %s + PendSV stack-limit + canary sweep\r\n",
                mpu_available() ? "MPU stack guards" : "(no MPU)");
    uart_puts(" [Isolation] 5 user tasks (unprivileged, MPU-confined, SVC "
              "syscalls); shell + idle privileged\r\n");
    uart_puts("\r\n");

    os_start();

    return 0;
}
