/* A misbehaving user program: tries to read kernel memory. The CPU must stop it. */
#include <stdint.h>
#include "usys.h"

void __attribute__((section(".text.start"), noreturn)) _start(void) {
    puts_user("evil: trying to read kernel memory...\n");

    volatile uint32_t *kernel_memory = (volatile uint32_t *)0x00100000;
    uint32_t stolen = *kernel_memory;
    (void)stolen;

    puts_user("evil: this line should never be printed\n");
    sys_exit(1);
}
