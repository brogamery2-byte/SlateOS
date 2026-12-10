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

.balign 4
.global user_libctest_start
.global user_libctest_end
user_libctest_start:
.incbin "build/libctest.elf"
user_libctest_end:

.balign 4
.global user_echo_start
.global user_echo_end
user_echo_start:
.incbin "build/echo.elf"
user_echo_end:

.balign 4
.global user_calc_start
.global user_calc_end
user_calc_start:
.incbin "build/calc.elf"
user_calc_end:

.section .note.GNU-stack,"",@progbits
