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

static inline int sys_write(int fd, const void *buf, uint32_t len) {
    return syscall3(SYS_WRITE, (uint32_t)fd, (uint32_t)buf, len);
}

static inline int sys_read(int fd, void *buf, uint32_t len) {
    return syscall3(SYS_READ, (uint32_t)fd, (uint32_t)buf, len);
}

static inline int sys_open(const char *path, int flags) {
    return syscall3(SYS_OPEN, (uint32_t)path, (uint32_t)flags, 0);
}

static inline int sys_close(int fd) {
    return syscall3(SYS_CLOSE, (uint32_t)fd, 0, 0);
}

static inline int sys_lseek(int fd, int offset, int whence) {
    return syscall3(SYS_LSEEK, (uint32_t)fd, (uint32_t)offset, (uint32_t)whence);
}

static inline int sys_stat(const char *path, struct sys_stat *st) {
    return syscall3(SYS_STAT, (uint32_t)path, (uint32_t)st, 0);
}

static inline int sys_readdir(int fd, uint32_t index, struct sys_dirent *out) {
    return syscall3(SYS_READDIR, (uint32_t)fd, index, (uint32_t)out);
}

static inline int sys_mkdir(const char *path) {
    return syscall3(SYS_MKDIR, (uint32_t)path, 0, 0);
}

static inline int sys_unlink(const char *path) {
    return syscall3(SYS_UNLINK, (uint32_t)path, 0, 0);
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

static inline int sys_fork(void) {
    return syscall3(SYS_FORK, 0, 0, 0);
}

static inline int sys_exec(const char *path, const char *args) {
    return syscall3(SYS_EXEC, (uint32_t)path, (uint32_t)args, 0);
}

static inline int sys_waitpid(int pid, int *status, int options) {
    return syscall3(SYS_WAITPID, (uint32_t)pid, (uint32_t)status, (uint32_t)options);
}

#endif
