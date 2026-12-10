/*
 * The user programs, built separately (see the Makefile) as ELF executables
 * and embedded into the kernel image as they are. user.c hands them to the
 * ELF loader when you run one.
 */
.section .rodata
.balign 4

.global user_hello_start
.global user_hello_end
user_hello_start:
.incbin "build/hello.elf"
user_hello_end:

.balign 4
.global user_evil_start
.global user_evil_end
user_evil_start:
.incbin "build/evil.elf"
user_evil_end:

.balign 4
.global user_counter_start
.global user_counter_end
user_counter_start:
.incbin "build/counter.elf"
user_counter_end:

.section .note.GNU-stack,"",@progbits
