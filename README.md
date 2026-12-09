<p align="center">
  <h1 align="center">NexusRTOS</h1>
  <p align="center">
    A preemptive real-time operating system kernel for ARM Cortex-M3
    <br />
    Written from scratch in C and ARM assembly &mdash; runs entirely on QEMU
  </p>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/arch-ARM_Cortex--M3-blue" alt="Architecture" />
  <img src="https://img.shields.io/badge/lang-C_|_ARM_ASM-green" alt="Language" />
  <img src="https://img.shields.io/badge/platform-QEMU-orange" alt="Platform" />
  <img src="https://img.shields.io/badge/tests-QEMU_integration-brightgreen" alt="Tests" />
  <img src="https://img.shields.io/badge/license-MIT-lightgrey" alt="License" />
</p>

---

## Overview

NexusRTOS is an RTOS kernel built from the ground up for the ARM Cortex-M3 (TI LM3S6965 Stellaris). It runs entirely in QEMU -- no physical hardware required.

The kernel provides preemptive multitasking, synchronization primitives, dynamic memory, **hardware-enforced stack protection with fault containment and automatic task restart**, and runtime instrumentation, in freestanding C and ARM Thumb-2 assembly with no library dependencies. Every feature below is exercised by a scripted QEMU integration test (`make test`) that runs in CI.

### Features

| Component | Description |
|:--|:--|
| **Scheduler** | Priority-based preemptive, round-robin at equal priority; O(1) task selection via a ready bitmap + `CLZ` |
| **Context Switch** | PendSV-based, hand-written Thumb-2 assembly, with a per-switch stack-limit check |
| **Task Isolation** | Application tasks run **unprivileged**: the MPU gives each one only its own 2 KB stack (RW, XN) and read-only flash. Kernel data, other stacks and peripherals are off-limits; every kernel service is an `SVC` system call whose pointer arguments are checked |
| **MPU Stack Guards** | 32-byte no-access PMSAv7 region at the bottom of the running task's stack, reprogrammed every switch -- overflow faults on the *first* bad store |
| **Fault Containment** | HardFault / MemManage / BusFault / UsageFault decoded (CFSR, MMFAR, BFAR); faulting task is restarted from its entry point or terminated, **mutexes it held are released and it is unlinked from every wait queue**, the rest of the system keeps running; faults in kernel context panic loudly |
| **Mutexes** | Recursive, priority inheritance (recomputed when a waiter times out), priority-ordered wait queue, direct ownership hand-off, per-task ownership list |
| **Timeouts** | `sem_wait_timeout`, `mutex_lock_timeout`, `mq_send_timeout`, `mq_recv_timeout` return `OS_ERR_TIMEOUT` after N ticks; `OS_NO_WAIT` / `OS_WAIT_FOREVER` |
| **Semaphores** | Counting, ISR-safe `sem_post` |
| **Message Queues** | Fixed-size ring-buffer IPC with blocking send/receive |
| **Heap Allocator** | First-fit, block splitting, full coalescing, double-free / foreign-pointer rejection |
| **KTrace** | Ring-buffer kernel event tracer with per-event-type filtering |
| **CPU Profiler** | Microsecond-resolution per-task CPU time (SysTick sub-tick interpolation) |
| **UART Driver** | Interrupt-driven RX into a ring buffer + semaphore; `printf` with width / `-` / `0` flags |
| **Debug Shell** | `ps`, `top`, `free`, `uptime`, `trace`, `fault`, `crash`, `ipc`, `mpu`, `version`, `reboot` |

---

## Quick Start

### Prerequisites

| Tool | Purpose |
|:--|:--|
| `arm-none-eabi-gcc` | ARM cross-compiler |
| `qemu-system-arm` | Cortex-M3 emulator |
| `make` | Build system |
| `python3` | Integration test harness (`make test`) |
| `arm-none-eabi-gdb` | Debugger (optional) |

<details>
<summary><strong>Installation</strong></summary>

**MSYS2 (Windows, UCRT64 shell):**
```bash
pacman -S make mingw-w64-ucrt-x86_64-arm-none-eabi-gcc mingw-w64-ucrt-x86_64-qemu
```

**Ubuntu / WSL:**
```bash
sudo apt install gcc-arm-none-eabi qemu-system-arm make python3
```

**macOS:**
```bash
brew install arm-none-eabi-gcc qemu
```
</details>

### Build, Run, Test

```bash
make          # compile (prints flash/RAM usage)
make run      # launch on QEMU -- Ctrl+A then X to exit
make test     # scripted QEMU session + 22 assertions (what CI runs)
```

On Windows, if `python3` is not on `PATH`: `make test PYTHON=python`.

### Example Session

Real output, captured by `tests/qemu_run.py`:

```
 v1.3.1 | ARM Cortex-M3 @ 50 MHz | MIT License
 -----------------------------------------------

 Initializing kernel...
 7 tasks created. Starting scheduler...
 [KTrace] Kernel event tracer active
 [Fault]  MPU stack guards + PendSV stack-limit + canary sweep

nexus> [producer ] sent: msg#0
[consumer ] recv: msg#0
[heartbeat] tick 0
[stress   ] online (restarts=0)

nexus> ps
ID  NAME            PRI  STATE  STACK  FAULTS
--  --------------  ---  -----  -----  ------
0   idle              0  READY    3%   0
1   heartbeat         2  BLOCK    5%   0
2   producer          3  BLOCK    8%   0
3   consumer          3  BLOCK    6%   0
4   stats             1  BLOCK    4%   0
5   shell             4  RUN     11%   0
6   stress            1  BLOCK    6%   0

nexus> mpu
MPU: 8 regions, CTRL=0x00000005 (ENABLE|PRIVDEFENA)
Guard region 7: RBAR=0x20003007 RASR=0x10000009 (32 B, no access, XN)
ID  NAME            GUARD (no access)        STACK TOP
--  --------------  -----------------------  ----------
0   idle            0x20000800-0x2000081f  0x20001000
...
6   stress          0x20003800-0x2000381f  0x20004000

nexus> crash
Injecting into 'stress': stack overflow (recursion)...
[FAULT] MPU fault in task 'stress' (id=6): stacking hit MPU region
[FAULT] MPU stack guard hit at 0x20003808 (guard 0x20003800-0x2000381f)
[FAULT] task 'stress' auto-restarted (crash #1)
[stress   ] online (restarts=1)

nexus> crash udf
Injecting into 'stress': undefined instruction...
[FAULT] USAGE fault in task 'stress' (id=6): undefined instruction
[FAULT] PC=0x00002a0e LR=0x00001731 CFSR=0x00010000
[FAULT] task 'stress' auto-restarted (crash #2)
[stress   ] online (restarts=2)

nexus> crash div0
Injecting into 'stress': divide-by-zero...
[FAULT] USAGE fault in task 'stress' (id=6): divide by zero
[FAULT] PC=0x000029fa LR=0x00001731 CFSR=0x02000000
[FAULT] task 'stress' auto-restarted (crash #3)
[stress   ] online (restarts=3)

nexus> fault
TICK      TYPE     TID  PC          ADDR        CFSR
--------  -------  ---  ----------  ----------  ----------
2216      MPU        6  -           0x20003808  0x00000092
2451      USAGE      6  0x00002a0e  -           0x00010000
2706      USAGE      6  0x000029fa  -           0x02000000
(3 faults recorded; '-' = not reported by the CPU)

nexus> trace faults
TICK      EVENT     TASK            EXTRA
--------  --------  --------------  -----
2216      MPU_FLT   stress          0x3808
2216      RESTART   stress          1
2451      FAULT     stress          0x2a0e
2451      RESTART   stress          2
2706      FAULT     stress          0x29fa
2706      RESTART   stress          3
```

The fault log shows only what the CPU actually reported. A MemManage or BusFault comes with the faulting data address (`MMFAR`/`BFAR`); a UsageFault has none, so its live message shows the caller (`LR`) instead and the log prints `-`. The stack-overflow fault has no PC because the exception-entry push itself hit the guard (`MSTKERR`), so there is no stacked frame to read. In the trace, `EXTRA` for fault events is the low half of the data address (or of the PC).

---

## Architecture

```
                    +------------------+
                    |     main.c       |  Application layer
                    |  (demo tasks)    |
                    +--------+---------+
                             |
          +------------------+------------------+
          |                  |                  |
   +------+------+   +------+------+   +-------+------+
   |   mutex.c   |   | semaphore.c |   |  msgqueue.c  |
   |  (pri-inh)  |   |  (counting) |   |  (ring buf)  |
   +------+------+   +------+------+   +-------+------+
          +------------------+------------------+
                             |   priority-ordered wait queues
               +-------------+-------------+
      +--------+--------+         +---------+--------+
      |   scheduler.c   |         |    ktrace.c      |
      | (bitmap + CLZ)  |         | (event tracer)   |
      | (CPU profiler)  |         +------------------+
      +--------+--------+
               |          +------------------+   +-----------+
               +----------+    fault.c       +---+   mpu.c   |
               |          | (decode/contain/ |   | (stack    |
               |          |  restart)        |   |  guards)  |
               |          +------------------+   +-----------+
  +------------+-------------+
  +--------+---------+ +-----+----------+
  | context_switch.s | |   sysclock.c   |
  | (PendSV + limit) | | (SysTick, us   |
  | (fault entry)    | |  clock, canary)|
  +--------+---------+ +-------+--------+
  +--------+-------------------+--------------+
  |  startup.c (vectors, PLL) | uart.c (IRQ)  |
  +-------------------------------------------+
  |        ARM Cortex-M3 (QEMU LM3S6965)      |
  +-------------------------------------------+
```

---

## Project Structure

```
nexus-rtos/
├── Makefile              Build / run / test / debug
├── linker.ld             Memory layout; reserves the MSP stack explicitly
├── .github/workflows/    CI: build with -Werror, run QEMU integration test
├── tests/qemu_run.py     Expect-style QEMU harness + assertions
│
├── include/
│   ├── os_config.h       Kernel configuration
│   ├── cortex_m3.h       Register definitions, intrinsics, irq_save/restore
│   ├── task.h            Task Control Block & API
│   ├── scheduler.h       Scheduler + wait-queue API
│   ├── mpu.h             MPU regions: flash, task stack, stack guard
│   ├── syscall.h         SVC numbers, KOBJ_* markers, user-side sys_* API
│   ├── fmt.h             printf formatter with a pluggable sink
│   ├── fault.h           Fault kinds, recovery API
│   └── ...               mutex, semaphore, msgqueue, heap, sysclock, uart, shell, ktrace
│
├── src/
│   ├── startup.c         Vector table (16 + 43 IRQs), PLL to 50 MHz, C runtime init
│   ├── context_switch.s  PendSV (stack-limit check, per-task CONTROL.nPRIV), SVC entry, fault entry
│   ├── scheduler.c       O(1) ready queues, wait queues, CPU accounting
│   ├── task.c            Task creation, stacks (2 KB aligned), delay, delete
│   ├── fault.c           Fault decode, containment, restart
│   ├── mpu.c             PMSAv7 regions, reprogrammed per task on every switch
│   ├── syscall.c         SVC dispatcher with argument validation (kernel side)
│   ├── libnexus.c        sys_* stubs + sys_printf (run inside user tasks)
│   ├── fmt.c             Formatter shared by kernel and user tasks
│   ├── sysclock.c        SysTick ISR, microsecond clock, canary sweep
│   ├── uart.c            IRQ-driven RX, printf
│   ├── shell.c           Debug shell
│   └── ...               mutex, semaphore, msgqueue, heap, ktrace, main
│
├── scripts/              Launch scripts (.bat / .sh)
└── notes/notes.pdf       Reference guide
```

---

## Shell Commands

| Command | Description |
|:--|:--|
| `ps` | Tasks with priority, state, stack high-water mark, fault count |
| `top` | Per-task CPU % (0.1% resolution) and context-switch count |
| `free` | Heap usage |
| `uptime` | System uptime |
| `trace [N\|faults\|clear]` | Last N kernel events (default 24), only fault events, or clear |
| `fault` | Fault history: tick, kind, task, PC, fault address, CFSR |
| `crash [stack\|udf\|div0\|lock\|wild\|periph\|svc]` | Make the unprivileged `stress` task overflow its stack, execute an undefined instruction, divide by zero, crash while holding the print mutex, write into kernel memory, write a UART register directly, or pass a kernel pointer to a system call |
| `ipc` | Live self-test of the timed waits: semaphore, queue full/empty, and a mutex held by `stress` (shows the priority-inheritance boost and its removal on timeout) |
| `mpu` | MPU regions of the running task, and every task's mode (user/priv) and guard |
| `version` | Kernel version and target |
| `reboot` | System reset via `AIRCR.SYSRESETREQ` |
| `help` | List commands |

---

## Design Notes

### Context Switching

PendSV (lowest exception priority) performs every switch:

1. Hardware stacks `{R0-R3, R12, LR, PC, xPSR}` on the task's PSP.
2. If the task is marked `fault_pending`, its context is dead: skip the save.
3. **Stack-limit check:** if saving `{R4-R11}` would cross into the guard, mark the task overflowed instead of saving (works even without an MPU).
4. `STMDB` saves `{R4-R11}`; `os_schedule()` accounts CPU time, picks the highest-priority ready task with one `CLZ`, and reprograms the MPU guard.
5. `LDMIA` restores `{R4-R11}`; exception return restores the hardware frame.

### Stack Layout and Protection

Stacks live in their own 2 KB-aligned array, outside the TCBs, so an overflow can no longer corrupt kernel scheduling state.

```
 stack_base + 0x000  +----------------------+  MPU region 7: no access, XN (32 B)
                     |  guard               |
 stack_base + 0x020  +----------------------+  <- stack_limit
                     |  canaries x4         |  checked by the SysTick sweep
 stack_base + 0x030  +----------------------+
                     |  0xA5A5A5A5 fill ... |  high-water mark for `ps`
                     |  live stack          |
 stack_base + 0x800  +----------------------+  initial PSP
```

Overflow is detected by three independent layers: the MPU guard (on the first store), the PendSV stack-limit check (at the next switch), and the canary sweep (within 16 ticks).

### Fault Containment and Restart

All detectors funnel into one path:

1. The detector records the fault (`fault` log + KTrace) and sets `t->fault_pending`.
2. For a hardware fault from task context, the handler points PSP at a small trampoline frame, so the exception return never touches the broken stack, and pends PendSV.
3. PendSV sees `fault_pending` and **does not save** the dead context.
4. `os_schedule()` calls `fault_recover_task()`, which first calls `os_task_detach()`: the task leaves its ready or wait queue, its pending timeout is cancelled, and every mutex it owns is handed to that mutex's next waiter (`[FAULT] released 1 mutex held by 'stress'`). Then a restartable task gets a freshly painted stack and a new frame at its entry point; any other task is terminated. `os_task_delete()` uses the same detach step.

A fault in handler mode (kernel code) is not recoverable and halts with a `[PANIC]` message.

### Priority Inheritance

When a higher-priority task blocks on a mutex, the owner is boosted to the waiter's priority. Each task keeps a list of the mutexes it owns, and its effective priority is always `max(base, highest waiter on any owned mutex)`. That value is recomputed on unlock, when ownership is handed over, and when a waiter gives up because its timeout expired, so a boost never outlives the waiter that caused it. On unlock, ownership passes directly to the highest-priority waiter. Wait queues are priority-ordered, FIFO among equals.

### Unprivileged Tasks and System Calls

`os_task_create_user()` marks a task unprivileged. PendSV sets `CONTROL.nPRIV` from the incoming task's TCB, and `os_schedule()` reprograms the MPU for it:

| Region | Range | Access | Purpose |
|:--|:--|:--|:--|
| 0 | flash, 256 KB | read-only, executable | code and constants |
| 4 | the task's stack, 2 KB | read/write, XN | the only RAM a user task can touch |
| 7 | bottom 32 B of that stack | no access, XN | overflow guard (wins over region 4) |

Privileged code keeps the default map (`PRIVDEFENA`). The shell and idle stay privileged; the five demo tasks run as user tasks.

A user task calls the kernel through `sys_*` functions (`syscall.h`) that execute `SVC #n`. The handler (`syscall.c`) validates every argument before using it:

- **Object pointers** must name a kernel object of the right type. Shared objects are declared with `KOBJ_MUTEX` / `KOBJ_SEM` / `KOBJ_MQ`, which place them in linker sections with known bounds; a pointer must fall inside the right section at a whole-object offset.
- **Buffers** must lie in the caller's own stack (or in flash, if the kernel only reads them).

A failed check is a fault of the caller (`SYSCALL` in the fault log), not an error code, so a task cannot use the kernel as a confused deputy to reach memory the MPU denies it.

Blocking calls never sleep inside the SVC handler. The kernel queues the caller, pends PendSV and returns `OS_BLOCKED`; the switch happens as the SVC returns. When the task runs again, the user-side stub asks for the outcome (`SYS_WAIT_RESULT`) or, for queues, retries with the time left.

`crash wild`, `crash periph` and `crash svc` show the three ways out being closed. With `stress` made privileged instead, the same `crash wild` write silently corrupts a mutex and the kernel later panics; as a user task it is stopped on the faulting store and only `stress` restarts.

### Timeouts

A timed wait puts the task on the object's wait queue *and* sets its tick countdown. Whichever comes first wins: the event (`sem_post`, `mutex_unlock`, a queue slot) pops the task and cancels the countdown, or SysTick reaches zero, removes the task from the wait queue, sets `timed_out` and wakes it. Both run with interrupts masked, so the two can never both happen. Message-queue waits loop, so they re-block for the time that is left.

### Memory Layout

| Region | Address | Size |
|:--|:--|:--|
| Flash | `0x00000000` | 256 KB (about 12 KB used) |
| SRAM | `0x20000000` | 64 KB (about 55 KB used: 32 KB task stacks, 16 KB heap, 2 KB MSP stack) |

`make` prints exact usage; the linker script fails the build if the MSP stack does not fit.

### Limitations

- **Large stack frames can step over the guard.** A single function frame larger than 32 bytes whose *first* store lands below the guard writes into the next stack down before any check fires. GCC's `-Wstack-usage=256` flags large frames at build time. ARMv8-M's `PSPLIM` removes this limit in hardware.
- **Semaphores have no owner.** A crashed task's mutexes are released, but a semaphore unit it was "holding" by convention cannot be returned automatically.
- **Priority inheritance is one level deep.** If the boosted owner is itself blocked on another mutex, that second owner is not boosted (no transitive inheritance).
- **User tasks have no data region.** Their only writable memory is their stack, so state lives in locals; shared data goes through kernel objects. Per-task data and peripheral regions are on the roadmap.
- **The shell is privileged.** It reads kernel structures directly for `ps`, `top` and `mpu`.
- **QEMU ignores unprivileged writes to system registers.** On silicon, an unprivileged write to the SCB (e.g. `AIRCR`) raises a BusFault; QEMU drops it silently. It has no effect either way, but the test uses a UART register, which the MPU catches identically in both.
- **QEMU timing is not cycle-accurate.** `make test` uses `-icount` so runs are deterministic; with the host clock (`--realtime`), Windows QEMU runs the guest clock noticeably slower than wall time.

---

## Testing

`tests/qemu_run.py` boots the image, waits for specific output (it never sleeps a fixed time), and drives the shell. It runs all commands, injects seven faults (including a crash while holding the print mutex and three isolation attacks from an unprivileged task), runs the `ipc` timeout self-test, waits for the system to keep producing output, reboots, and then asserts 40 properties of the transcript. Examples: aligned `ps` columns, `MPU stack guard hit`, a real PC for the UDF fault, the held mutex released and no deadlock afterwards, each timed wait expiring after the right number of ms, the PI boost to 4 dropping back to 1 on timeout, no `[PANIC]`, no raw `%`-specifiers.

```bash
make test                               # deterministic (-icount), ~2 s
python3 tests/qemu_run.py --realtime    # host clock
python3 tests/qemu_run.py               # just print the transcript
```

---

## Debugging

```bash
make debug    # starts QEMU paused + GDB
```

```gdb
break PendSV_Handler            # context switch
break fault_handler_c           # any HardFault/MemManage/BusFault/UsageFault
print current_task->name        # running task
print current_task->run_us      # CPU time (us)
x/12x current_task->stack_base  # guard + canaries
```

---

## Configuration

All tunables live in [`include/os_config.h`](include/os_config.h):

| Define | Default | Description |
|:--|:--|:--|
| `MAX_TASKS` | 16 | Maximum concurrent tasks |
| `MAX_PRIORITY_LEVELS` | 8 | Priority levels (0 = lowest, max 32) |
| `STACK_SIZE` | 512 words | Per-task stack (2 KB) |
| `HEAP_SIZE` | 16 KB | Dynamic memory pool |
| `SYSTICK_FREQ_HZ` | 1000 | Tick rate (1 ms) |
| `CPU_FREQ_HZ` | 50 MHz | Core clock (PLL configured in `startup.c`) |
| `TRACE_BUF_SIZE` | 256 | KTrace ring buffer entries |
| `STACK_GUARD_WORDS` | 8 | MPU guard size (32 B, the minimum region) |
| `STACK_CANARY_WORDS` | 4 | Canary words above the guard |

---

## Roadmap

Following the compartmentalization blueprint (OPEC-style isolation on QEMU's MPU):

- [x] Phase 0 -- reproducible QEMU harness and CI
- [x] Phase 2 (part) -- stacks moved out of TCBs, 2 KB aligned, MPU stack guards
- [x] Phase 3 -- MemManage/BusFault/UsageFault wired into contained recovery
- [x] Phase 1 -- unprivileged tasks + SVC system-call layer with argument validation
- [ ] Phase 2 (rest) -- per-task data and peripheral regions
- [x] Kernel-object cleanup on restart (release held mutexes, unlink from wait queues)
- [x] Blocking calls with timeouts
- [ ] Delta-list delay queue (O(1) tick), transitive priority inheritance

---

## License

MIT License. See [LICENSE](LICENSE) for details.
