#ifndef SLATEOS_PROCESS_H
#define SLATEOS_PROCESS_H

#include <stdint.h>
#include "regs.h"

/*
 * Process control for user programs: fork, exec and wait.
 *
 *   fork   make a copy of the calling process. The child continues from the
 *          same place with 0 as the result; the parent gets the child's id.
 *   exec   replace the calling process's program with another one. The
 *          process keeps its id and its open files.
 *   wait   wait for a child to end and collect its exit code.
 *
 * They are called from the system call handler with the saved registers of
 * the calling process.
 */
int process_fork(const struct regs *r);                                /* child id, or -1 */
int process_exec(struct regs *r, uint32_t path_ptr, uint32_t args_ptr); /* -1 if it fails. On success the program is replaced */
int process_wait(uint32_t pid, uint32_t status_ptr, uint32_t options);  /* child id, 0 (WNOHANG) or -1 */

/* Used by fork and exec. */
uint32_t aspace_clone(uint32_t src);       /* a copy of all the user memory of an address space, or 0 */
void aspace_clear_user(uint32_t aspace);   /* free all user memory of an address space, but keep it */

#endif
