#ifndef SLATEOS_TASK_H
#define SLATEOS_TASK_H

#include <stdint.h>
#include <stdbool.h>
#include "syscall.h"

#define MAX_TASKS       16
#define TASK_STACK_SIZE 8192
#define TASK_NAME_LEN   16
#define TASK_INVALID    0xFFFFFFFFu

enum task_state {
    TASK_UNUSED = 0,   /* free slot in the task table */
    TASK_READY,        /* can run, waiting for its turn */
    TASK_RUNNING,      /* running right now */
    TASK_SLEEPING,     /* waiting for a time to pass */
    TASK_DEAD,         /* finished, waiting to be cleaned up */
    TASK_ZOMBIE        /* cleaned up, but its parent has not collected the exit code yet */
};

struct task {
    uint32_t id;
    char name[TASK_NAME_LEN];
    enum task_state state;
    uint32_t esp;          /* saved stack pointer while the task is not running */
    uint8_t *stack;        /* lowest address of its kernel stack (0 for the boot task) */
    uint32_t wake_tick;    /* when a sleeping task should wake up */
    uint32_t cpu_ticks;    /* timer ticks spent running */
    uint32_t work;         /* a counter tasks can use to show progress */
    bool user;             /* runs a user program (ring 3) and owns an address space */
    uint32_t pagedir;      /* its address space (page directory); 0 = the kernel's own */
    uint32_t user_entry;   /* user programs: the address to start running at */
    uint32_t user_sp;      /* user programs: the stack pointer to start with */
    uint32_t brk;          /* user programs: the current end of the heap */
    int fds[FD_MAX];       /* user programs: file descriptor -> VFS handle, -1 if not open */
    uint32_t parent;       /* the process that forked this one, or TASK_INVALID */
    int exit_code;         /* how the program ended: the code it passed to exit, or an error */
};

typedef void (*task_entry_t)(void *arg);

void sched_init(void);                 /* turns the running code into task 0 and starts the scheduler */
void sched_tick(uint32_t now);         /* called by the timer interrupt */

uint32_t task_create(const char *name, task_entry_t entry, void *arg);   /* id, or TASK_INVALID */
/*
 * Same, for a user program. The task takes over the address space and frees it
 * when it is cleaned up. user_entry, user_sp and brk say where the program
 * starts, what its stack pointer is and where its heap begins.
 */
uint32_t task_create_user(const char *name, task_entry_t entry, void *arg, uint32_t pagedir,
                          uint32_t user_entry, uint32_t user_sp, uint32_t brk);
/* A task for the child of a fork: it has the parent's name, heap end and open files, and the parent as its parent. */
uint32_t task_create_forked(const struct task *parent, task_entry_t entry, void *arg, uint32_t pagedir);
void task_yield(void);                 /* give up the rest of this time slice */
void task_sleep(uint32_t ms);
void task_exit(void);
bool task_kill(uint32_t id);
bool task_alive(uint32_t id);          /* still running, ready or sleeping? */
void task_reap(void);                  /* free the stacks, address spaces and open files of finished tasks */

/*
 * Has a child of parent_id ended? pid is the child to look for, or TASK_INVALID for any.
 * Returns the child's id and stores its exit code if one has ended (the child is then
 * gone for good), 0 if there are matching children but none has ended, -1 if there are none.
 */
int task_wait_poll(uint32_t parent_id, uint32_t pid, int *code);

struct task *task_current(void);
const struct task *task_slot(uint32_t index);   /* look at one slot of the task table */
const char *task_state_name(enum task_state s);

#endif
