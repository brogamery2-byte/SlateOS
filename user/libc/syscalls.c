/* The SlateOS-specific functions of the C library: thin wrappers around system calls. */
#include <slateos.h>
#include "usys.h"

int getpid(void) {
    return sys_getpid();
}

void msleep(uint32_t milliseconds) {
    sys_sleep(milliseconds);
}

uint32_t uptime_ms(void) {
    return sys_uptime();
}

void yield(void) {
    sys_yield();
}

void *sbrk(int increment) {
    return (void *)sys_sbrk(increment);   /* -1 becomes (void *)-1, the error value */
}
