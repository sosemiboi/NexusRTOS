#!/usr/bin/env python3
"""
NexusRTOS QEMU integration test.

Boots nexus-rtos.elf on QEMU's lm3s6965evb, drives the UART shell
expect-style (each step waits for specific output rather than sleeping a
fixed time, so it is robust on slow or coarse-timer hosts), captures the
whole transcript, then checks it.  Non-zero exit on any failure, so it is
the CI gate as well as a demo recorder.

    python tests/qemu_run.py                  # run + print transcript
    python tests/qemu_run.py --check          # ...and assert on it
    python tests/qemu_run.py --log run.log    # also save the transcript
    python tests/qemu_run.py --realtime       # host clock instead of -icount

By default QEMU runs with `-icount shift=0,sleep=off`: guest time is derived
from the instruction count and idle periods are skipped, so runs are fast
and deterministic on every host.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def kernel_version():
    """NEXUS_VERSION_STR from include/os_config.h, so the banner check
    follows the version instead of hard-coding it."""
    cfg = open(os.path.join(HERE, "..", "include", "os_config.h")).read()
    return re.search(r'NEXUS_VERSION_STR\s+"([^"]+)"', cfg).group(1)
ROOT = os.path.dirname(HERE)
PROMPT = "nexus> "


def find_qemu():
    for name in ("qemu-system-arm", "qemu-system-arm.exe"):
        p = shutil.which(name)
        if p:
            return p
    for p in (r"C:\msys64\ucrt64\bin\qemu-system-arm.exe",
              r"C:\Program Files\qemu\qemu-system-arm.exe"):
        if os.path.exists(p):
            return p
    sys.exit("qemu-system-arm not found on PATH")


class Target:
    def __init__(self, elf, fast=False):
        cmd = [find_qemu(), "-M", "lm3s6965evb", "-display", "none",
               "-monitor", "none", "-serial", "stdio", "-kernel", elf]
        if fast:
            cmd += ["-icount", "shift=0,sleep=off"]
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT)
        self.buf = ""
        self.pos = 0                  # expect() cursor
        self.lock = threading.Lock()
        self.t0 = time.time()
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        while True:
            b = self.proc.stdout.read1(4096)
            if not b:
                break
            with self.lock:
                self.buf += b.decode("ascii", "replace").replace("\r", "")

    def expect(self, pattern, timeout=15.0):
        rx = re.compile(pattern, re.M)
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                m = rx.search(self.buf, self.pos)
                if m:
                    self.pos = m.end()
                    return True
            time.sleep(0.02)
        print(f"!! timeout waiting for /{pattern}/ "
              f"after {time.time() - self.t0:.1f}s", file=sys.stderr)
        return False

    def send(self, line, wait_prompt=True, timeout=10.0):
        # Type like a human: the shell echoes per character.
        for ch in line + "\n":
            self.proc.stdin.write(ch.encode())
            self.proc.stdin.flush()
            time.sleep(0.005)
        if wait_prompt:
            return self.expect(re.escape(PROMPT), timeout)
        return True

    def close(self):
        self.proc.kill()
        self.proc.wait()
        time.sleep(0.1)
        with self.lock:
            return self.buf


def scenario(t):
    """The scripted session.  Returns False if a step timed out."""
    ok = True
    ok &= t.expect(re.escape(PROMPT), 20)
    ok &= t.expect(r"\[heartbeat\] tick 1\b", 20)
    for cmd in ("help", "ps", "top", "free", "uptime", "mpu", "version"):
        ok &= t.send(cmd)

    # Three different fault classes, each must be contained + restarted.
    t.send("crash", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=1\)", 15)
    t.send("crash udf", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=2\)", 15)
    t.send("crash div0", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=3\)", 15)

    # Crash while holding the print mutex: recovery must free it, or every
    # task that prints deadlocks (the heartbeat check below would hang).
    t.send("crash lock", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=4\)", 15)
    # Dump now: how many ticks pass while the harness types depends on the
    # host's speed (-icount sleep=off), so later the 256-entry ring may wrap.
    ok &= t.send("trace faults")

    # Isolation: an unprivileged task must not be able to write kernel
    # memory, touch system registers, or get the kernel to do either.
    t.send("crash wild", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=5\)", 15)
    t.send("crash periph", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=6\)", 15)
    t.send("crash svc", wait_prompt=False)
    ok &= t.expect(r"online \(restarts=7\)", 15)
    ok &= t.send("trace faults")   # before the 256-entry ring wraps

    # Timed waits on semaphore, queue and mutex (incl. PI on timeout).
    ok &= t.send("ipc", timeout=20)

    # The rest of the system must keep running afterwards.
    ok &= t.expect(r"\[heartbeat\] tick \d+", 20)
    ok &= t.expect(r"\[stats    \] tasks=7", 90)
    for cmd in ("ps", "fault", "trace 8", "bogus"):
        ok &= t.send(cmd)

    # Warm reset must bring the whole system back.
    t.send("reboot", wait_prompt=False)
    ok &= t.expect(r"Initializing kernel", 15)
    ok &= t.expect(re.escape(PROMPT), 15)
    ok &= t.send("uptime")
    return ok


CHECKS = [
    ("kernel boots",               r"Starting scheduler"),
    ("shell banner",               r"NexusRTOS Shell v" + re.escape(kernel_version())),
    ("heartbeat task runs",        r"\[heartbeat\] tick 2"),
    ("producer sends",             r"\[producer \] sent: msg#2"),
    ("consumer receives",          r"\[consumer \] recv: msg#1"),
    ("stats task reports",         r"\[stats    \] tasks=7"),
    ("ps: aligned columns",        r"^0   idle              0  "),
    ("ps: shell at prio 4",        r"^5   shell             4  "),
    ("top: idle dominates CPU",    r"^0   idle\s+[5-9]\d\.\d%"),
    ("mpu: guard region listed",   r"Guard region 7: RBAR=0x2000"),
    ("MPU catches stack overflow", r"MPU stack guard hit at 0x2000"),
    ("UsageFault: undefined instr", r"USAGE fault in task 'stress'.*undefined"),
    ("UsageFault: divide by zero", r"USAGE fault in task 'stress'.*divide by zero\n\[FAULT\] PC=0x0000\w{4} LR=0x"),
    ("restart #7 from entry",      r"auto-restarted \(crash #7\)"),
    ("crash frees held mutex",     r"released 1 mutex held by 'stress'"),
    ("no deadlock after lock crash", r"crash #4\)[\s\S]*\[heartbeat\] tick"),
    ("trace: mutex release event", r"MTX_RLS\s+stress"),
    ("sem wait times out",         r"sem   wait  empty,  50 ms : TIMEOUT after 5\d ms"),
    ("sem wait succeeds if posted", r"sem   wait  posted        : OK"),
    ("mq recv times out",          r"mq    recv  empty,  20 ms : TIMEOUT after 2\d ms"),
    ("mq send times out when full", r"mq    send  full,   20 ms : TIMEOUT after 2\d ms"),
    ("mq keeps data",              r"mq    recv  full          : OK \(value 42\)"),
    ("mutex lock times out",       r"mutex lock  held,   50 ms : TIMEOUT after 5\d ms"),
    ("PI boost, dropped on timeout", r"'stress' 1 -> 4 while we waited, back to 1"),
    ("mutex handed over on unlock", r"mutex lock  held, 1000 ms : OK "),
    ("fault log: 7 records",       r"\(7 faults recorded"),
    ("ps: app tasks run as user",  r"^1   heartbeat         2  \w+\s+\d+%\s+\d+\s+user$"),
    ("ps: shell stays privileged", r"^5   shell             4  \w+\s+\d+%\s+\d+\s+priv$"),
    ("mpu: flash region read-only", r"^Region 0: RBAR=0x00000000 .*read-only"),
    ("mpu: stack region rw + XN",  r"^Region 4: RBAR=0x2000\w+ .*2048 B  read/write  XN"),
    ("isolation: kernel write blocked",
     r"MPU fault in task 'stress' \(id=6\): data access violation\n"
     r"\[FAULT\] PC=0x0000\w{4} addr=0x200000\w\w"),
    ("isolation: peripheral access blocked",
     r"MPU fault in task 'stress' \(id=6\): data access violation\n"
     r"\[FAULT\] PC=0x0000\w{4} addr=0x4000c000"),
    ("isolation: bad syscall pointer rejected",
     r"SYSCALL fault in task 'stress' \(id=6\): svc #3 rejected, buffer outside"),

    ("fault log: UDF has real PC", r"USAGE\s+6\s+0x0000[0-9a-f]{4}(?<!0x00000000)\s+-\s+0x00010000"),
    ("ps: stress shows 7 faults",  r"^6   stress            1  \w+\s+\d+%\s+7\s+user$"),
    ("trace: restart events",      r"RESTART\s+stress"),
    ("unknown cmd handled",        r"unknown command 'bogus'"),
    ("reboot brings system back",  r"Rebooting\.\.\.[\s\S]*Initializing kernel"),
    ("no kernel panic",            None),
    ("no raw printf specifiers",   None),
]


def check(out):
    failed = 0
    for name, pat in CHECKS:
        if name == "no kernel panic":
            ok = "[PANIC]" not in out
        elif name == "no raw printf specifiers":
            ok = re.search(r"%-?\d*[sudx]", out) is None
        else:
            ok = re.search(pat, out, re.M) is not None
        print(f"  [{'PASS' if ok else 'FAIL'}] {name}")
        failed += not ok
    return failed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", default=os.path.join(ROOT, "nexus-rtos.elf"))
    ap.add_argument("--log")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--realtime", action="store_true",
                    help="use the host clock instead of the deterministic "
                         "-icount virtual clock (slow/jittery on Windows)")
    a = ap.parse_args()

    t = Target(a.elf, fast=not a.realtime)
    try:
        steps_ok = scenario(t)
    finally:
        out = t.close()
    elapsed = time.time() - t.t0

    if a.log:
        with open(a.log, "w", newline="\n") as f:
            f.write(out)
    if not a.quiet:
        print(out)
    if a.check:
        print("=" * 60)
        print(f"NexusRTOS integration checks ({elapsed:.1f}s)")
        n = check(out)
        if not steps_ok:
            print("  [FAIL] scenario step timed out (see stderr)")
            n += 1
        total = len(CHECKS) + 1
        print(f"{total - n}/{total} passed")
        sys.exit(1 if n else 0)


if __name__ == "__main__":
    main()
