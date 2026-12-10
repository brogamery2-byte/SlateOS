/* A misbehaving user program: tries to read kernel memory. The CPU must stop it. */
#include <stdio.h>
#include <stdint.h>

int main(void) {
    puts("evil: trying to read kernel memory...");

    volatile uint32_t *kernel_memory = (volatile uint32_t *)0x00100000;
    uint32_t stolen = *kernel_memory;
    (void)stolen;

    puts("evil: this line should never be printed");
    return 1;
}
