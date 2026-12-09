/*
 * NexusRTOS - Real-Time Operating System for ARM Cortex-M
 * Copyright (c) 2026 - MIT License (see LICENSE)
 */

#include "shell.h"
#include "uart.h"
#include "scheduler.h"
#include "heap.h"
#include "sysclock.h"
#include "task.h"
#include "os_config.h"
#include "ktrace.h"
#include "fault.h"
#include "mpu.h"
#include "cortex_m3.h"
#include "semaphore.h"
#include "msgqueue.h"
#include <stddef.h>

/* Tell the 'stress' task what to do next (it sleeps on this queue). */
static void stress_command(uint32_t cmd) {
    if (mq_send_timeout(&stress_ctl, &cmd, OS_NO_WAIT) != OS_OK)
        uart_puts("stress: command queue full\r\n");
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return 0;
    }
    return *a == *b;
}

static const char *state_name(task_state_t s) {
    switch (s) {
    case TASK_READY:      return "READY";
    case TASK_RUNNING:    return "RUN";
    case TASK_BLOCKED:    return "BLOCK";
    case TASK_SUSPENDED:  return "SUSP";
    case TASK_TERMINATED: return "TERM";
    }
    return "?";
}

static void cmd_ps(void) {
    uart_puts("ID  NAME            PRI  STATE  STACK  FAULTS  MODE\r\n");
    uart_puts("--  --------------  ---  -----  -----  ------  ----\r\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = os_task_get((uint8_t)i);
        if (t->state == TASK_TERMINATED)
            continue;
        uart_printf("%-2u  %-14s  %3u  %-5s  %3u%%   %-6u  %s\r\n",
                    t->id, t->name, t->priority, state_name(t->state),
                    os_task_stack_used_pct(t), t->fault_count,
                    t->unpriv ? "user" : "priv");
    }
}

static void cmd_top(void) {
    uint64_t now = os_get_time_us();
    if (now == 0) now = 1;

    uart_puts("ID  NAME             CPU%   SWITCHES\r\n");
    uart_puts("--  --------------  ------  --------\r\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = os_task_get((uint8_t)i);
        if (t->state == TASK_TERMINATED)
            continue;
        uint64_t run = t->run_us;
        if (t == os_get_current_task())
            run += now - t->last_in_us;
        uint32_t permille = (uint32_t)((run * 1000u) / now);
        uart_printf("%-2u  %-14s  %3u.%u%%  %u\r\n", t->id, t->name,
                    permille / 10, permille % 10, t->switch_count);
    }
    uart_printf("(uptime: %u ms)\r\n", (uint32_t)(now / 1000u));
}

static void cmd_free(void) {
    uart_printf("Heap used : %u bytes\r\n", os_heap_used());
    uart_printf("Heap free : %u bytes\r\n", os_heap_free());
    uart_printf("Total     : %u bytes\r\n", (unsigned)HEAP_SIZE);
}

static void cmd_uptime(void) {
    uint32_t ticks = os_get_ticks();
    uint32_t sec   = ticks / SYSTICK_FREQ_HZ;
    uart_printf("Uptime: %u min %u sec (%u ticks)\r\n",
                sec / 60, sec % 60, ticks);
}

static void cmd_version(void) {
    uart_printf("NexusRTOS v%s\r\n", NEXUS_VERSION_STR);
    uart_puts("Target : ARM Cortex-M3 (LM3S6965) @ 50 MHz\r\n");
    uart_printf("MPU    : %s\r\n",
                mpu_available() ? "stack guards + user-task isolation"
                                : "not present");
    uart_puts("License: MIT\r\n");
}

static const struct {
    const char *name;
    uint32_t    cmd;
    const char *what;
} crash_modes[] = {
    { "stack",  CRASH_STACK,  "stack overflow (recursion)" },
    { "udf",    CRASH_UDF,    "undefined instruction" },
    { "div0",   CRASH_DIV0,   "divide-by-zero" },
    { "lock",   CRASH_LOCK,   "crash while holding the print mutex" },
    { "wild",   CRASH_WILD,   "stray write into kernel memory" },
    { "periph", CRASH_PERIPH, "direct write to the UART0 registers" },
    { "svc",    CRASH_SVC,    "syscall with a kernel pointer" },
};

static void cmd_crash(const char *arg) {
    if (arg == NULL)
        arg = "stack";
    for (unsigned i = 0; i < sizeof(crash_modes) / sizeof(crash_modes[0]); i++) {
        if (str_eq(arg, crash_modes[i].name)) {
            uart_printf("Injecting into 'stress': %s...\r\n",
                        crash_modes[i].what);
            stress_command(crash_modes[i].cmd);
            return;
        }
    }
    uart_puts("usage: crash [stack|udf|div0|lock|wild|periph|svc]\r\n");
}

/* ---- ipc: live self-test of the timed blocking calls --------------- */

static const char *result_name(int r) {
    if (r == OS_OK)          return "OK";
    if (r == OS_ERR_TIMEOUT) return "TIMEOUT";
    return "ERROR";
}

static tcb_t *find_task(const char *name) {
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        tcb_t *t = os_task_get(i);
        if (t->state != TASK_TERMINATED && str_eq(t->name, name))
            return t;
    }
    return NULL;
}

static void cmd_ipc(void) {
    static semaphore_t sem;
    static msgqueue_t  q;
    static uint32_t    qbuf[2];
    uint32_t t0, v = 42, out = 0;
    int r;

    sem_init(&sem, 0);
    t0 = os_get_ticks();
    r  = sem_wait_timeout(&sem, 50);
    uart_printf("sem   wait  empty,  50 ms : %-7s after %u ms\r\n",
                result_name(r), os_get_ticks() - t0);
    sem_post(&sem);
    r = sem_wait_timeout(&sem, 50);
    uart_printf("sem   wait  posted        : %s\r\n", result_name(r));

    mq_init(&q, qbuf, sizeof(uint32_t), 2);
    t0 = os_get_ticks();
    r  = mq_recv_timeout(&q, &out, 20);
    uart_printf("mq    recv  empty,  20 ms : %-7s after %u ms\r\n",
                result_name(r), os_get_ticks() - t0);
    (void)mq_send_timeout(&q, &v, OS_NO_WAIT);
    (void)mq_send_timeout(&q, &v, OS_NO_WAIT);
    t0 = os_get_ticks();
    r  = mq_send_timeout(&q, &v, 20);
    uart_printf("mq    send  full,   20 ms : %-7s after %u ms\r\n",
                result_name(r), os_get_ticks() - t0);
    r = mq_recv_timeout(&q, &out, OS_NO_WAIT);
    uart_printf("mq    recv  full          : %s (value %u)\r\n",
                result_name(r), out);

    /* Mutex: let the low-priority 'stress' task take demo_lock, then try
     * to get it from here (prio 4) with a timeout. */
    tcb_t *st = find_task("stress");
    if (st == NULL) {
        uart_puts("mutex test skipped: 'stress' is not running\r\n");
        return;
    }
    st->prio_peak = st->base_priority;     /* kernel tracks the PI boost */
    stress_command(STRESS_HOLD);
    for (int i = 0; i < 50 && demo_lock.owner != st; i++)
        os_task_delay(10);
    if (demo_lock.owner != st) {
        uart_puts("mutex test skipped: 'stress' did not take the lock\r\n");
        return;
    }
    t0 = os_get_ticks();
    r  = mutex_lock_timeout(&demo_lock, 50);
    uart_printf("mutex lock  held,   50 ms : %-7s after %u ms\r\n",
                result_name(r), os_get_ticks() - t0);
    uart_printf("  priority inheritance    : 'stress' %u -> %u while we "
                "waited, back to %u after timeout\r\n",
                st->base_priority, st->prio_peak, st->priority);
    t0 = os_get_ticks();
    r  = mutex_lock_timeout(&demo_lock, 1000);
    uart_printf("mutex lock  held, 1000 ms : %-7s after %u ms (handed over)\r\n",
                result_name(r), os_get_ticks() - t0);
    if (r == OS_OK)
        (void)mutex_unlock(&demo_lock);
}

static void cmd_help(void) {
    uart_puts("Commands:\r\n");
    uart_puts("  ps                  - list tasks (stack = high-water mark)\r\n");
    uart_puts("  top                 - per-task CPU usage\r\n");
    uart_puts("  free                - heap memory usage\r\n");
    uart_puts("  uptime              - system uptime\r\n");
    uart_puts("  trace [N|faults|clear] - kernel event trace (last N, default 24)\r\n");
    uart_puts("  fault               - fault history log\r\n");
    uart_puts("  crash [stack|udf|div0|lock|wild|periph|svc]\r\n");
    uart_puts("                      - inject a fault into 'stress' (user task)\r\n");
    uart_puts("  ipc                 - self-test timed sem/queue/mutex waits\r\n");
    uart_puts("  mpu                 - MPU regions and per-task isolation\r\n");
    uart_puts("  version             - kernel version\r\n");
    uart_puts("  reboot              - system reset\r\n");
    uart_puts("  help                - this message\r\n");
}

static uint32_t parse_uint(const char *s, uint32_t dflt) {
    if (s == NULL || *s < '0' || *s > '9')
        return dflt;
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10u + (uint32_t)(*s++ - '0');
    return v;
}

static void shell_exec(char *line) {
    /* split "cmd arg" */
    char *arg = NULL;
    for (char *p = line; *p; p++) {
        if (*p == ' ') {
            *p = '\0';
            arg = p + 1;
            while (*arg == ' ') arg++;
            if (*arg == '\0') arg = NULL;
            break;
        }
    }

    if      (str_eq(line, "ps"))      cmd_ps();
    else if (str_eq(line, "top"))     cmd_top();
    else if (str_eq(line, "free"))    cmd_free();
    else if (str_eq(line, "uptime"))  cmd_uptime();
    else if (str_eq(line, "trace")) {
        if (arg && str_eq(arg, "clear")) {
            ktrace_clear();
            uart_puts("Trace buffer cleared.\r\n");
        } else if (arg && str_eq(arg, "faults")) {
            ktrace_dump(TRACE_BUF_SIZE, TRACE_FAULTS);
        } else {
            ktrace_dump(parse_uint(arg, 24), TRACE_ALL);
        }
    }
    else if (str_eq(line, "fault"))   fault_dump();
    else if (str_eq(line, "crash"))   cmd_crash(arg);
    else if (str_eq(line, "ipc"))     cmd_ipc();
    else if (str_eq(line, "mpu"))     mpu_dump();
    else if (str_eq(line, "version")) cmd_version();
    else if (str_eq(line, "reboot")) {
        uart_puts("Rebooting...\r\n");
        SCB_AIRCR = SCB_AIRCR_RESET;
        while (1) ;
    }
    else if (str_eq(line, "help"))    cmd_help();
    else    uart_printf("nexus: unknown command '%s'\r\n", line);
}

void shell_task(void *arg) {
    (void)arg;
    char line[64];
    int  pos = 0;

    /* Characters now arrive by interrupt; uart_getc() sleeps on a
     * semaphore, so the shell no longer starves lower-priority tasks. */
    uart_enable_rx_irq();

    uart_puts("\r\n +-------------------------------+\r\n");
    uart_printf(" |  NexusRTOS Shell v%-12s|\r\n", NEXUS_VERSION_STR);
    uart_puts(" |  Type 'help' for commands     |\r\n");
    uart_puts(" +-------------------------------+\r\n");
    uart_puts("nexus> ");

    while (1) {
        char c = uart_getc();
        if (c == '\r' || c == '\n') {
            uart_puts("\r\n");
            line[pos] = '\0';
            if (pos > 0)
                shell_exec(line);
            pos = 0;
            uart_puts("nexus> ");
        } else if (c == '\b' || c == 127) {
            if (pos > 0) {
                pos--;
                uart_puts("\b \b");
            }
        } else if (c >= ' ' && pos < (int)sizeof(line) - 1) {
            line[pos++] = c;
            uart_putc(c);
        }
    }
}
