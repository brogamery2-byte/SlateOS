/*
 * Tiny helper library for SlateOS user programs: system call wrappers.
 * There is no C library yet, so everything is written here by hand.
 *
 * Rules for user programs for now: no global variables without a value
 * (there is no .bss), no standard library, and _start must be the entry point.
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

static inline void puts_user(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    sys_write(s, n);
}

static inline void put_num(uint32_t v) {
    char buf[12];
    char out[12];
    int i = 0, n = 0;
    if (v == 0) buf[i++] = '0';
    while (v) {
        buf[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (i) out[n++] = buf[--i];
    sys_write(out, (uint32_t)n);
}

#endif
