/* A well-behaved user program: prints, asks the kernel for its id, sleeps, exits. */
#include <stdint.h>
#include "usys.h"

void __attribute__((section(".text.start"), noreturn)) _start(void) {
    puts_user("Hello from user mode (ring 3)!\n");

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
