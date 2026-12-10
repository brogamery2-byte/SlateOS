#ifndef LIBC_FCNTL_H
#define LIBC_FCNTL_H

#include "syscall.h"   /* O_RDONLY, O_WRONLY, O_RDWR, O_CREAT, O_TRUNC, O_APPEND */

int open(const char *path, int flags);   /* returns a file descriptor, or -1 */

#endif
