target remote localhost:3333
load nexus-rtos.elf
break main
break fault_handler_c
continue
