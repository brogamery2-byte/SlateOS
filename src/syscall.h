#ifndef SLATEOS_SYSCALL_H
#define SLATEOS_SYSCALL_H

#include <stdint.h>

/*
 * System call numbers. Shared by the kernel and by user programs.
 *
 * A program makes a system call with the instruction  int $0x80  and
 *   eax = the call number
 *   ebx, ecx, edx = the arguments
 * The result comes back in eax. A negative result is an error.
 */
#define SYS_EXIT    0   /* exit(code) */
#define SYS_WRITE   1   /* write(fd, buffer, length): fd 1 and 2 are the console. Returns the bytes written */
#define SYS_GETPID  2   /* getpid(): the id of the calling task */
#define SYS_SLEEP   3   /* sleep(milliseconds) */
#define SYS_UPTIME  4   /* uptime(): milliseconds since boot */
#define SYS_YIELD   5   /* yield(): give up the rest of the time slice */
#define SYS_SBRK    6   /* sbrk(increment): grow the heap, returns the old end of it, or -1 */
#define SYS_GETCHAR 7   /* getchar(): wait for a key, returns the character */
#define SYS_OPEN    8   /* open(path, flags): returns a file descriptor */
#define SYS_READ    9   /* read(fd, buffer, length): fd 0 is the keyboard. Returns bytes read, 0 at the end of a file */
#define SYS_CLOSE   10  /* close(fd) */
#define SYS_LSEEK   11  /* lseek(fd, offset, whence): returns the new position */
#define SYS_STAT    12  /* stat(path, struct sys_stat *) */
#define SYS_READDIR 13  /* readdir(fd, index, struct sys_dirent *): 1 if an entry was stored, 0 past the end */
#define SYS_MKDIR   14  /* mkdir(path) */
#define SYS_UNLINK  15  /* unlink(path): delete a file or an empty directory */
#define SYS_FORK    16  /* fork(): copy this process. Returns the child's id in the parent and 0 in the child */
#define SYS_EXEC    17  /* exec(path, args): replace this process's program. Only returns (-1) if it fails */
#define SYS_WAITPID 18  /* waitpid(pid, &status, options): wait for a child to end. pid -1 means any child */

/* flags for open */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  4    /* create the file if it does not exist */
#define O_TRUNC  8    /* make an existing file empty */
#define O_APPEND 16   /* every write goes to the end */

/* whence for lseek */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* options for waitpid */
#define WNOHANG 1     /* do not wait: return 0 if no child has ended yet */

#define FD_MAX       16   /* file descriptors per process: 0 keyboard, 1 and 2 console, 3 to 15 files */
#define SYS_NAME_MAX 48   /* longest file name, including the end marker */

struct sys_stat {
    uint32_t size;
    uint32_t is_dir;
};

struct sys_dirent {
    uint32_t size;
    uint32_t is_dir;
    char name[SYS_NAME_MAX];
};

#endif
