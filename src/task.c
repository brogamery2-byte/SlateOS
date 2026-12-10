/*
 * SlateOS tasks and scheduler
 *
 * A task is one flow of execution with its own stack. The timer interrupt
 * switches between ready tasks every tick (round robin), so they appear to
 * run at the same time. Most tasks are kernel threads (ring 0). A task can
 * also run a user program in ring 3 (see user.c), and then it has an
 * address space of its own.
 */
#include "task.h"
#include "mem.h"
#include "cpu.h"
#include "gdt.h"
#include "fsys.h"

/* from switch.s */
extern void switch_context(uint32_t *old_esp, uint32_t new_esp);
extern void task_trampoline(void);

static struct task tasks[MAX_TASKS];
static struct task *current = 0;
static struct task *idle = 0;
static uint32_t cur_index = 0;
static uint32_t next_id = 0;
static uint32_t sched_now = 0;      /* the timer tick count, as of the last tick */
static bool sched_ready = false;

static void copy_name(char *dst, const char *src) {
    uint32_t i = 0;
    for (; i < TASK_NAME_LEN - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* Runs when nothing else can. hlt sleeps the CPU until the next interrupt. */
static void idle_task(void *arg) {
    (void)arg;
    for (;;) __asm__ volatile("hlt");
}

/* Pick the next task and switch to it. Interrupts must be off. */
static void schedule(void) {
    if (!sched_ready) return;

    /* wake up sleepers whose time has come */
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state == TASK_SLEEPING && (int32_t)(sched_now - t->wake_tick) >= 0)
            t->state = TASK_READY;
    }

    struct task *prev = current;
    if (prev->state == TASK_RUNNING) prev->state = TASK_READY;

    /* round robin: look at the tasks after this one, wrapping around */
    struct task *next = 0;
    for (uint32_t i = 1; i <= MAX_TASKS && !next; i++) {
        struct task *t = &tasks[(cur_index + i) % MAX_TASKS];
        if (t->state == TASK_READY && t != idle) next = t;
    }
    if (!next) next = idle;   /* nothing else wants the CPU */

    next->state = TASK_RUNNING;
    if (next == prev) return;

    current = next;
    cur_index = (uint32_t)(next - tasks);

    /* If this task is in user mode when the next interrupt arrives, the CPU
       must start on this task's own kernel stack. */
    if (next->stack) tss_set_kernel_stack((uint32_t)next->stack + TASK_STACK_SIZE);

    /* Every task sees its own address space. The kernel is mapped in all of
       them, so the code that is running right now keeps working. */
    paging_switch(next->pagedir);

    switch_context(&prev->esp, next->esp);
    /* We only get here again when prev is scheduled the next time. */
}

void sched_init(void) {
    uint32_t f = irq_save();

    /* Task 0 is the code that is already running (kernel_main and the shell). */
    tasks[0].id = next_id++;
    copy_name(tasks[0].name, "shell");
    tasks[0].state = TASK_RUNNING;
    for (uint32_t i = 0; i < FD_MAX; i++) tasks[0].fds[i] = -1;
    current = &tasks[0];
    cur_index = 0;

    task_create("idle", idle_task, 0);   /* lands in slot 1 */
    idle = &tasks[1];

    sched_ready = true;
    irq_restore(f);
}

void sched_tick(uint32_t now) {
    sched_now = now;
    if (!sched_ready) return;
    current->cpu_ticks++;
    schedule();   /* preempt: every tick the next task gets the CPU */
}

static uint32_t create(const char *name, task_entry_t entry, void *arg, bool user, uint32_t pagedir,
                       uint32_t user_entry, uint32_t user_sp, uint32_t brk) {
    uint32_t f = irq_save();   /* the task table and the heap must not change under us */

    struct task *t = 0;
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            t = &tasks[i];
            break;
        }
    }
    uint8_t *stack = t ? kmalloc(TASK_STACK_SIZE) : 0;
    if (!t || !stack) {
        irq_restore(f);
        return TASK_INVALID;
    }

    t->id = next_id++;
    copy_name(t->name, name);
    t->stack = stack;
    t->wake_tick = 0;
    t->cpu_ticks = 0;
    t->work = 0;
    t->user = user;
    t->pagedir = user ? pagedir : 0;
    t->user_entry = user_entry;
    t->user_sp = user_sp;
    t->brk = brk;
    for (uint32_t i = 0; i < FD_MAX; i++) t->fds[i] = -1;   /* no files open */

    /*
     * Build the stack the way switch_context expects to find it, so that
     * switching to this task "returns" into task_trampoline.
     * From the top of the stack downward:
     *   return address (task_trampoline), then ebp, ebx, esi, edi.
     * The trampoline calls ebx(esi).
     */
    uint32_t *sp = (uint32_t *)(stack + TASK_STACK_SIZE);
    *--sp = (uint32_t)task_trampoline;
    *--sp = 0;                   /* ebp */
    *--sp = (uint32_t)entry;     /* ebx: the function to run */
    *--sp = (uint32_t)arg;       /* esi: its argument */
    *--sp = 0;                   /* edi */
    t->esp = (uint32_t)sp;

    t->state = TASK_READY;
    uint32_t id = t->id;
    irq_restore(f);
    return id;
}

uint32_t task_create(const char *name, task_entry_t entry, void *arg) {
    return create(name, entry, arg, false, 0, 0, 0, 0);
}

uint32_t task_create_user(const char *name, task_entry_t entry, void *arg, uint32_t pagedir,
                          uint32_t user_entry, uint32_t user_sp, uint32_t brk) {
    return create(name, entry, arg, true, pagedir, user_entry, user_sp, brk);
}

void task_yield(void) {
    uint32_t f = irq_save();
    schedule();
    irq_restore(f);
}

void task_sleep(uint32_t ms) {
    uint32_t f = irq_save();
    uint32_t n = (ms + 9) / 10;   /* the timer ticks every 10 ms */
    if (n == 0) n = 1;
    current->wake_tick = sched_now + n;
    current->state = TASK_SLEEPING;
    schedule();
    irq_restore(f);
}

/* Called when a task's function returns, or when a user program exits or crashes. Never returns. */
void task_exit(void) {
    (void)irq_save();
    current->state = TASK_DEAD;
    schedule();
    for (;;) __asm__ volatile("hlt");   /* not reached */
}

bool task_kill(uint32_t id) {
    bool found = false;
    uint32_t f = irq_save();
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state == TASK_UNUSED || t->state == TASK_DEAD || t->id != id) continue;
        if (t == current || t == idle || t == &tasks[0]) break;   /* never the shell or idle */
        t->state = TASK_DEAD;
        found = true;
        break;
    }
    irq_restore(f);
    return found;
}

bool task_alive(uint32_t id) {
    bool alive = false;
    uint32_t f = irq_save();
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        const struct task *t = &tasks[i];
        if (t->id == id && t->state != TASK_UNUSED && t->state != TASK_DEAD) alive = true;
    }
    irq_restore(f);
    return alive;
}

/* A task can't free its own stack while it is still using it, so finished
   tasks are cleaned up later by somebody else. */
void task_reap(void) {
    uint32_t f = irq_save();
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state == TASK_DEAD && t != current && t->stack) {
            if (t->user) {
                fsys_close_all(t->fds);       /* close the files it left open */
                aspace_destroy(t->pagedir);   /* give back all of the program's memory */
                t->pagedir = 0;
                t->user = false;
            }
            kfree(t->stack);
            t->stack = 0;
            t->state = TASK_UNUSED;
        }
    }
    irq_restore(f);
}

struct task *task_current(void) {
    return current;
}

const struct task *task_slot(uint32_t index) {
    return index < MAX_TASKS ? &tasks[index] : 0;
}

const char *task_state_name(enum task_state s) {
    switch (s) {
    case TASK_READY:    return "ready";
    case TASK_RUNNING:  return "running";
    case TASK_SLEEPING: return "sleeping";
    case TASK_DEAD:     return "dead";
    default:            return "unused";
    }
}
