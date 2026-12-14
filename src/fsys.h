#ifndef SLATEOS_FSYS_H
#define SLATEOS_FSYS_H

#include <stdint.h>

/*
 * The file system calls of user programs (open, read, write, close, lseek,
 * stat, readdir, mkdir, unlink). They work on the file descriptors of the
 * running process and check every pointer the program passes in.
 * Returns the result for eax: a size, a descriptor, 0 or a negative error.
 */
int fsys_call(uint32_t num, uint32_t a, uint32_t b, uint32_t c);

/* Close all the files in a process's descriptor table (when the process ends). */
void fsys_close_all(int *fds);

/*
 * Give a new process (the child of a fork) the same open files as its parent.
 * The two then share each open file, including its position. A file is only
 * really closed when every process that has it open has closed it.
 */
void fsys_dup_fds(int *dst, const int *src);

#endif
