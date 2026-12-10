/* A well-behaved user program: prints, asks the kernel for its id, sleeps, exits. */
#include <stdint.h>
#include "usys.h"

/* Zero-initialised global data. It lives in .bss, which takes no space in the
   ELF file: the kernel's ELF loader must provide it as zeroed memory. */
static volatile uint32_t table[256];

void __attribute__((section(".text.start"), noreturn)) _start(void) {
    puts_user("Hello from user mode (ring 3)!\n");

    uint32_t sum = 0;
    for (uint32_t i = 0; i < 256; i++) sum += table[i];
    puts_user(sum == 0 ? "The bss section is zeroed, as it should be.\n"
                       : "BUG: the bss section was not zeroed!\n");

    puts_user("My task id is ");
    put_num((uint32_t)sys_getpid());
    puts_user(".\n");

    puts_user("Sleeping for 200 ms...\n");
    uint32_t before = sys_uptime();
    sys_sleep(200);
    uint32_t after = sys_uptime();

    puts_user("Slept for about ");
    put_num(after - before);
    puts_user(" ms. Goodbye!\n");

    sys_exit(0);
}
