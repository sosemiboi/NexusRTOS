/* Linker script for LM3S6965 (Cortex-M3) — QEMU target */

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 256K
    SRAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}

_estack = ORIGIN(SRAM) + LENGTH(SRAM);   /* top of SRAM — initial MSP */
_Min_Stack_Size = 0x800;                 /* 2 KB reserved for MSP (handlers) */

SECTIONS
{
    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } > FLASH

    .text :
    {
        . = ALIGN(4);
        *(.text)
        *(.text*)
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
        _etext = .;
    } > FLASH

    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > SRAM AT> FLASH

    .bss :
    {
        . = ALIGN(4);
        _sbss = .;
        /* Kernel objects reachable from user tasks (KOBJ_* in syscall.h).
         * The syscall layer accepts only pointers inside these ranges, at
         * a whole-object offset. */
        . = ALIGN(4);
        __kobj_mutex_start = .;
        KEEP(*(.bss.kobj.mutex))
        __kobj_mutex_end = .;
        __kobj_sem_start = .;
        KEEP(*(.bss.kobj.sem))
        __kobj_sem_end = .;
        __kobj_mq_start = .;
        KEEP(*(.bss.kobj.mq))
        __kobj_mq_end = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > SRAM

    /* Main (MSP) stack used by main() and all exception handlers.
     * Reserved explicitly so .bss can never silently grow into it. */
    ._stack (NOLOAD) :
    {
        . = ALIGN(8);
        _sstack = .;
        . = . + _Min_Stack_Size;
        . = ALIGN(8);
    } > SRAM

    ASSERT(_sstack + _Min_Stack_Size <= _estack, "SRAM overflow: no room for MSP stack")
}
