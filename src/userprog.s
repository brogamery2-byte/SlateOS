/*
 * The user programs, built separately (see the Makefile) and embedded into
 * the kernel image as raw bytes. user.c copies them into user memory.
 */
.section .rodata
.balign 4

.global user_hello_start
.global user_hello_end
user_hello_start:
.incbin "build/hello.bin"
user_hello_end:

.balign 4
.global user_evil_start
.global user_evil_end
user_evil_start:
.incbin "build/evil.bin"
user_evil_end:

.balign 4
.global user_counter_start
.global user_counter_end
user_counter_start:
.incbin "build/counter.bin"
user_counter_end:

.section .note.GNU-stack,"",@progbits
