# NexusRTOS - Real-Time Operating System for ARM Cortex-M
# Copyright (c) 2026 - MIT License (see LICENSE)

PREFIX  = arm-none-eabi-
CC      = $(PREFIX)gcc
AS      = $(PREFIX)gcc
LD      = $(PREFIX)gcc
OBJCOPY = $(PREFIX)objcopy
SIZE    = $(PREFIX)size
GDB     = $(PREFIX)gdb
QEMU    = qemu-system-arm
PYTHON ?= python3

TARGET  = nexus-rtos

ARCH    = -mcpu=cortex-m3 -mthumb
CFLAGS  = $(ARCH) -std=gnu11 -Os -g \
          -Wall -Wextra -Wshadow -Wstack-usage=256 \
          -ffreestanding -fno-common -ffunction-sections -fdata-sections \
          -Iinclude -MMD -MP $(CFLAGS_EXTRA)
ASFLAGS = $(ARCH) -g
LDFLAGS = $(ARCH) -nostdlib -T linker.ld \
          -Wl,-Map=$(TARGET).map,--gc-sections,--print-memory-usage
LDLIBS  = -lgcc

C_SRCS  = src/startup.c   \
          src/scheduler.c  \
          src/task.c       \
          src/sysclock.c   \
          src/mutex.c      \
          src/semaphore.c  \
          src/msgqueue.c   \
          src/heap.c       \
          src/uart.c       \
          src/fmt.c        \
          src/syscall.c    \
          src/libnexus.c   \
          src/shell.c      \
          src/ktrace.c     \
          src/fault.c      \
          src/mpu.c        \
          src/main.c

S_SRCS  = src/context_switch.s

OBJS    = $(C_SRCS:.c=.o) $(S_SRCS:.s=.o)
DEPS    = $(C_SRCS:.c=.d)

# ---- Rules -------------------------------------------------------------
all: $(TARGET).bin
	$(SIZE) $(TARGET).elf

$(TARGET).elf: $(OBJS) linker.ld
	$(LD) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

%.o: %.s
	$(AS) $(ASFLAGS) -c -o $@ $<

-include $(DEPS)

# ---- Run / Test / Debug ------------------------------------------------
run: $(TARGET).elf
	$(QEMU) -M lm3s6965evb -nographic -kernel $(TARGET).elf

# Scripted QEMU session + assertions (used by CI)
test: $(TARGET).elf
	$(PYTHON) tests/qemu_run.py --check --log test-run.log

debug: $(TARGET).elf
	$(QEMU) -M lm3s6965evb -nographic -kernel $(TARGET).elf -S -gdb tcp::3333 &
	$(GDB) $(TARGET).elf -x .gdbinit

clean:
	rm -f $(OBJS) $(DEPS) $(TARGET).elf $(TARGET).bin $(TARGET).map test-run.log

.PHONY: all run test debug clean
