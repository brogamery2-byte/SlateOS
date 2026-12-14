/*
 * fork, exec and wait.
 *
 * The classic Unix way to start a program is two steps: fork makes a copy of
 * the running process, and exec makes the copy run a different program. In
 * between, the copy can rearrange things (which files it has open, for
 * instance), which is what a shell does.
 */
#include "process.h"
#include "task.h"
#include "user.h"
#include "mem.h"
#include "vfs.h"
#include "fsys.h"
#include "cpu.h"
#include "kstring.h"
#include "elf.h"

#define WNOHANG 1

extern void fork_return(const struct regs *r);   /* switch.s */

/* ---------- address spaces: copy and clear ---------- */

/* Copy every user page of src into a new address space, at the same addresses. */
uint32_t aspace_clone(uint32_t src) {
    uint32_t dst = aspace_create();
    if (!dst) return 0;

    const uint32_t *pd = (const uint32_t *)src;
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t pde = pd[i];
        if (!(pde & PAGE_PRESENT) || !(pde & PAGE_USER)) continue;   /* kernel entries are shared, not copied */

        const uint32_t *table = (const uint32_t *)(pde & 0xFFFFF000u);
        for (uint32_t j = 0; j < 1024; j++) {
            uint32_t pte = table[j];
            if (!(pte & PAGE_PRESENT)) continue;

            uint32_t frame = pmm_alloc_frame();
            if (!frame) {
                aspace_destroy(dst);
                return 0;
            }
            const uint32_t *from = (const uint32_t *)(pte & 0xFFFFF000u);
            uint32_t *to = (uint32_t *)frame;
            for (uint32_t w = 0; w < PAGE_SIZE / 4; w++) to[w] = from[w];   /* RAM is identity-mapped everywhere */

            uint32_t virt = (i << 22) | (j << 12);
            if (!aspace_map(dst, virt, frame, PAGE_USER | (pte & PAGE_WRITE))) {
                pmm_free_frame(frame);
                aspace_destroy(dst);
                return 0;
            }
        }
    }
    return dst;
}

/* Free all the user pages and page tables, but keep the page directory (and the kernel part of it). */
void aspace_clear_user(uint32_t aspace) {
    uint32_t *pd = (uint32_t *)aspace;
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t pde = pd[i];
        if (!(pde & PAGE_PRESENT) || !(pde & PAGE_USER)) continue;

        uint32_t *table = (uint32_t *)(pde & 0xFFFFF000u);
        for (uint32_t j = 0; j < 1024; j++) {
            if (table[j] & PAGE_PRESENT) pmm_free_frame(table[j] & 0xFFFFF000u);
        }
        pmm_free_frame((uint32_t)table);
        pd[i] = 0;
    }

    /* the CPU may still remember the old translations: loading CR3 again forgets them */
    uint32_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(cr3) : "memory");
}

/* ---------- fork ---------- */

/* The first thing the child's task does: return to user mode as if it had just come back from fork. */
static void fork_child_entry(void *arg) {
    struct regs local = *(struct regs *)arg;   /* take our own copy on this task's stack... */
    uint32_t f = irq_save();
    kfree(arg);                                /* ...so the one in the heap can go */
    irq_restore(f);
    fork_return(&local);                       /* never comes back */
}

int process_fork(const struct regs *r) {
    struct task *parent = task_current();
    if (!parent->user) return -1;

    uint32_t f = irq_save();

    uint32_t aspace = aspace_clone(parent->pagedir);
    if (!aspace) {
        irq_restore(f);
        return -1;
    }

    /* the child must start with the registers the parent has now */
    struct regs *copy = kmalloc(sizeof *copy);
    if (!copy) {
        aspace_destroy(aspace);
        irq_restore(f);
        return -1;
    }
    *copy = *r;

    uint32_t id = task_create_forked(parent, fork_child_entry, copy, aspace);
    if (id == TASK_INVALID) {
        kfree(copy);
        aspace_destroy(aspace);
        irq_restore(f);
        return -1;
    }

    irq_restore(f);
    return (int)id;
}

/* ---------- exec ---------- */

static const char *base_name(const char *path) {
    const char *last = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' && p[1]) last = p + 1;
    }
    return last;
}

int process_exec(struct regs *r, uint32_t path_ptr, uint32_t args_ptr) {
    struct task *t = task_current();
    if (!t->user) return -1;

    /* copy the strings out of the old program's memory first: it is about to be thrown away */
    char path[VFS_PATH_MAX];
    char args[128];
    if (!user_copy_string(path_ptr, path, sizeof path)) return -1;
    args[0] = 0;
    if (args_ptr && !user_copy_string(args_ptr, args, sizeof args)) return -1;

    uint32_t f = irq_save();

    /* make sure the new program is there and is valid before anything is destroyed */
    uint8_t *image = 0;
    uint32_t size = 0;
    if (user_read_program(path, &image, &size) < 0) {
        irq_restore(f);
        return -1;
    }
    if (!elf_check(image, size)) {
        kfree(image);
        irq_restore(f);
        return -1;
    }

    /* point of no return: throw the old program away and build the new one in the same address space */
    aspace_clear_user(t->pagedir);
    uint32_t entry = 0, sp = 0;
    bool ok = user_build_image(t->pagedir, image, size, base_name(path), args, &entry, &sp);
    kfree(image);
    if (!ok) {   /* out of memory: there is nothing left to go back to */
        irq_restore(f);
        task_exit();
    }

    t->brk = USER_HEAP_BASE;
    const char *name = base_name(path);
    uint32_t n = 0;
    for (; n < TASK_NAME_LEN - 1 && name[n]; n++) t->name[n] = name[n];
    t->name[n] = 0;

    /*
     * The system call returns through the saved registers. Rewrite them, and
     * it will "return" into the new program's first instruction.
     */
    r->eip = entry;
    r->useresp = sp;
    r->eflags = 0x202;
    r->eax = r->ebx = r->ecx = r->edx = r->esi = r->edi = r->ebp = 0;

    irq_restore(f);
    return 0;
}

/* ---------- wait ---------- */

int process_wait(uint32_t pid, uint32_t status_ptr, uint32_t options) {
    struct task *me = task_current();

    for (;;) {
        task_reap();   /* a child that just ended becomes a zombie here */

        int code = 0;
        int r = task_wait_poll(me->id, pid, &code);
        if (r < 0) return -1;   /* no such child */
        if (r > 0) {            /* a child has ended: here is its id and exit code */
            if (status_ptr && user_range_ok(status_ptr, 4)) *(int *)status_ptr = code;
            return r;
        }
        if (options & WNOHANG) return 0;   /* children exist, but none has ended yet */
        task_sleep(10);
    }
}
