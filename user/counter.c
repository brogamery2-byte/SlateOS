/*
 * Counts to 105 in a variable of its own, five steps, printing every step.
 * Run two copies at the same time: both have the variable at the very same
 * address, yet each counts 101 to 105 by itself, because each process has
 * its own memory.
 */
#include <stdint.h>
#include "usys.h"

static volatile uint32_t counter = 100;   /* a global with a starting value, so it ends up in the program image */

void __attribute__((section(".text.start"), noreturn)) _start(void) {
    uint32_t pid = (uint32_t)sys_getpid();

    for (int step = 0; step < 5; step++) {
        counter++;

        char line[80];
        uint32_t n = 0;
        buf_puts(line, &n, "[pid ");
        buf_num(line, &n, pid);
        buf_puts(line, &n, "] counter at ");
        buf_hex(line, &n, (uint32_t)&counter);
        buf_puts(line, &n, " = ");
        buf_num(line, &n, counter);
        buf_puts(line, &n, "\n");
        sys_write(line, n);

        sys_sleep(300);
    }

    sys_exit(0);
}
