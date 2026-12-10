/*
 * Counts to 105 in a variable of its own, five steps, printing every step.
 * Run two copies at the same time: both have the variable at the very same
 * address, yet each counts 101 to 105 by itself, because each process has
 * its own memory.
 */
#include <stdio.h>
#include <stdint.h>
#include <slateos.h>

static volatile uint32_t counter = 100;

int main(void) {
    int pid = getpid();

    for (int step = 0; step < 5; step++) {
        counter++;
        printf("[pid %d] counter at %p = %u\n", pid, (void *)&counter, counter);
        msleep(300);
    }
    return 0;
}
