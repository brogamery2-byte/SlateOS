#ifndef LIBC_UNISTD_H
#define LIBC_UNISTD_H

#include "syscall.h"   /* SEEK_SET, SEEK_CUR, SEEK_END, WNOHANG */

int read(int fd, void *buf, unsigned int count);          /* bytes read, 0 at the end, -1 on error */
int write(int fd, const void *buf, unsigned int count);
int close(int fd);
int lseek(int fd, int offset, int whence);                /* the new position, or -1 */
int unlink(const char *path);                             /* delete a file or an empty directory */

/*
 * Processes.
 *   fork    copy this process. Returns the child's id in the parent, 0 in the child, -1 on error
 *   exec    replace this process's program with the one in path. args is the command line
 *           after the program name ("a b c", or NULL). Returns only if it fails: -1
 *   waitpid wait for a child to end. pid -1 means any child. The exit code is stored in *status.
 *           Returns the child's id, -1 if there is no such child, and 0 with WNOHANG when
 *           nobody has ended yet
 *   wait    waitpid(-1, status, 0)
 *   spawn   fork and exec in one go: start the program in path and return its process id,
 *           or -1 if the program can't be started. It does not wait for it
 */
int fork(void);
int exec(const char *path, const char *args);
int waitpid(int pid, int *status, int options);
int wait(int *status);
int spawn(const char *path, const char *args);

#endif
