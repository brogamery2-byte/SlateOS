#ifndef LIBC_UNISTD_H
#define LIBC_UNISTD_H

#include "syscall.h"   /* SEEK_SET, SEEK_CUR, SEEK_END */

int read(int fd, void *buf, unsigned int count);          /* bytes read, 0 at the end, -1 on error */
int write(int fd, const void *buf, unsigned int count);
int close(int fd);
int lseek(int fd, int offset, int whence);                /* the new position, or -1 */
int unlink(const char *path);                             /* delete a file or an empty directory */

#endif
