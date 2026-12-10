/*
 * Tiny helper library for SlateOS user programs: system call wrappers.
 * There is no C library yet, so everything is written here by hand.
 *
 * Rules for user programs for now: no global variables without a value
 * (there is no .bss, so give globals a non-zero starting value), no standard
 * library, and _start must be the entry point.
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

/*
 * Building a whole line in a buffer and printing it with one sys_write keeps
 * the line in one piece, even when other programs print at the same time.
 * buf is the buffer and *n is how many characters it holds so far.
 */
static inline void buf_puts(char *buf, uint32_t *n, const char *s) {
    while (*s) buf[(*n)++] = *s++;
}

static inline void buf_num(char *buf, uint32_t *n, uint32_t v) {
    char tmp[12];
    int i = 0;
    if (v == 0) tmp[i++] = '0';
    while (v) {
        tmp[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (i) buf[(*n)++] = tmp[--i];
}

static inline void buf_hex(char *buf, uint32_t *n, uint32_t v) {
    buf[(*n)++] = '0';
    buf[(*n)++] = 'x';
    for (int i = 28; i >= 0; i -= 4) {
        uint32_t d = (v >> i) & 0xF;
        buf[(*n)++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
    }
}

#endif
