/* A well-behaved user program: prints, asks the kernel for its id, sleeps, exits. */
#include <stdio.h>
#include <stdint.h>
#include <slateos.h>

/* Zero-initialised global data. It lives in .bss, which takes no space in the
   ELF file: the kernel's ELF loader must provide it as zeroed memory. */
static volatile uint32_t table[256];

int main(void) {
    puts("Hello from user mode (ring 3)!");

    uint32_t sum = 0;
    for (uint32_t i = 0; i < 256; i++) sum += table[i];
    puts(sum == 0 ? "The bss section is zeroed, as it should be."
                  : "BUG: the bss section was not zeroed!");

    printf("My task id is %d.\n", getpid());

    puts("Sleeping for 200 ms...");
    uint32_t before = uptime_ms();
    msleep(200);
    uint32_t after = uptime_ms();

    printf("Slept for about %u ms. Goodbye!\n", after - before);
    return 0;
}
