#ifndef SLATEOS_SYSCALL_H
#define SLATEOS_SYSCALL_H

/*
 * System call numbers. Shared by the kernel and by user programs.
 *
 * A program makes a system call with the instruction  int $0x80  and
 *   eax = the call number
 *   ebx, ecx, edx = the arguments
 * The result comes back in eax.
 */
#define SYS_EXIT    0   /* exit(code) */
#define SYS_WRITE   1   /* write(buffer, length): print text, returns the length or -1 */
#define SYS_GETPID  2   /* getpid(): the id of the calling task */
#define SYS_SLEEP   3   /* sleep(milliseconds) */
#define SYS_UPTIME  4   /* uptime(): milliseconds since boot */
#define SYS_YIELD   5   /* yield(): give up the rest of the time slice */
#define SYS_SBRK    6   /* sbrk(increment): grow the heap, returns the old end of it, or -1 */
#define SYS_GETCHAR 7   /* getchar(): wait for a key, returns the character */

#endif
