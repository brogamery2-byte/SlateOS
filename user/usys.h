/*
 * Tiny helper library for SlateOS user programs: raw system call wrappers.
 * This is the lowest layer. The C library (user/libc) is built on top of it,
 * and ordinary programs use the C library instead of calling these directly.
 */
#ifndef USYS_H
#define USYS_H

#include <stdint.h>
#include "syscall.h"

static inline int syscall3(uint32_t num, uint32_t a, uint32_t b, uint32_t c) {
    int ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a), "c"(b), "d"(c) : "memory");
    return ret;
}

static inline __attribute__((noreturn)) void sys_exit(int code) {
    syscall3(SYS_EXIT, (uint32_t)code, 0, 0);
    for (;;) {}
}

static inline int sys_write(const char *s, uint32_t len) {
    return syscall3(SYS_WRITE, (uint32_t)s, len, 0);
}

static inline int sys_getpid(void) {
    return syscall3(SYS_GETPID, 0, 0, 0);
}

static inline void sys_sleep(uint32_t ms) {
    syscall3(SYS_SLEEP, ms, 0, 0);
}

static inline uint32_t sys_uptime(void) {
    return (uint32_t)syscall3(SYS_UPTIME, 0, 0, 0);
}

static inline void sys_yield(void) {
    syscall3(SYS_YIELD, 0, 0, 0);
}

static inline int sys_sbrk(int increment) {
    return syscall3(SYS_SBRK, (uint32_t)increment, 0, 0);
}

static inline int sys_getchar(void) {
    return syscall3(SYS_GETCHAR, 0, 0, 0);
}

#endif
