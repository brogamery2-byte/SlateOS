/*
 * SlateOS user programs: loading them into user memory and starting them.
 *
 * The programs are built separately (user/*.c) and embedded in the kernel as
 * raw bytes. To run one, we copy it into fresh frames, map those frames at
 * USER_BASE with the "user" flag, add a stack, and start a task that jumps
 * to ring 3.
 *
 * Limitation: all user programs share one address space, so only one can
 * run at a time. Per-process address spaces come next.
 */
#include "user.h"
#include "mem.h"
#include "task.h"
#include "cpu.h"

extern void enter_user_mode(uint32_t entry, uint32_t user_stack);   /* switch.s */

extern const uint8_t user_hello_start[], user_hello_end[];   /* userprog.s */
extern const uint8_t user_evil_start[], user_evil_end[];

struct user_program {
    const char *name;
    const uint8_t *start;
    const uint8_t *end;
};

static const struct user_program programs[] = {
    { "hello", user_hello_start, user_hello_end },
    { "evil",  user_evil_start,  user_evil_end  },
};

#define NPROGRAMS ((uint32_t)(sizeof(programs) / sizeof(programs[0])))

static bool user_busy = false;
static uint32_t user_code_pages = 0;

static bool same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

const char *user_program_name(uint32_t index) {
    return index < NPROGRAMS ? programs[index].name : 0;
}

/* Runs inside the new task, in kernel mode, and never comes back. */
static void user_task_entry(void *arg) {
    (void)arg;
    enter_user_mode(USER_BASE, USER_STACK_TOP);
}

enum user_result user_run(const char *name, uint32_t *task_id) {
    const struct user_program *prog = 0;
    for (uint32_t i = 0; i < NPROGRAMS; i++) {
        if (same(name, programs[i].name)) prog = &programs[i];
    }
    if (!prog) return USER_NO_SUCH_PROGRAM;

    uint32_t f = irq_save();
    if (user_busy) {
        irq_restore(f);
        return USER_BUSY;
    }
    user_busy = true;
    user_code_pages = 0;

    uint32_t size = (uint32_t)(prog->end - prog->start);
    uint32_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages == 0) pages = 1;
    bool ok = pages <= USER_CODE_MAX_PAGES;

    /* code and data: copy the program into frames mapped at USER_BASE */
    for (uint32_t i = 0; ok && i < pages; i++) {
        uint32_t frame = pmm_alloc_frame();
        if (!frame) {
            ok = false;
            break;
        }
        uint8_t *dst = (uint8_t *)frame;   /* RAM is identity-mapped, so the kernel can write it */
        uint32_t off = i * PAGE_SIZE;
        uint32_t n = size > off ? size - off : 0;
        if (n > PAGE_SIZE) n = PAGE_SIZE;
        for (uint32_t j = 0; j < n; j++) dst[j] = prog->start[off + j];
        for (uint32_t j = n; j < PAGE_SIZE; j++) dst[j] = 0;

        if (!paging_map(USER_BASE + off, frame, PAGE_USER | PAGE_WRITE)) {
            pmm_free_frame(frame);
            ok = false;
            break;
        }
        user_code_pages = i + 1;
    }

    /* stack: empty zeroed pages just below USER_STACK_TOP */
    for (uint32_t i = 0; ok && i < USER_STACK_PAGES; i++) {
        uint32_t frame = pmm_alloc_frame();
        if (!frame) {
            ok = false;
            break;
        }
        uint8_t *dst = (uint8_t *)frame;
        for (uint32_t j = 0; j < PAGE_SIZE; j++) dst[j] = 0;
        if (!paging_map(USER_STACK_TOP - (i + 1) * PAGE_SIZE, frame, PAGE_USER | PAGE_WRITE)) {
            pmm_free_frame(frame);
            ok = false;
            break;
        }
    }

    uint32_t id = TASK_INVALID;
    if (ok) id = task_create_user(prog->name, user_task_entry, 0);
    if (id == TASK_INVALID) {
        user_release();
        irq_restore(f);
        return USER_NO_MEMORY;
    }

    *task_id = id;
    irq_restore(f);
    return USER_OK;
}

void user_release(void) {
    uint32_t f = irq_save();
    for (uint32_t i = 0; i < user_code_pages; i++) {
        uint32_t phys = paging_unmap(USER_BASE + i * PAGE_SIZE);
        if (phys) pmm_free_frame(phys);
    }
    for (uint32_t i = 0; i < USER_STACK_PAGES; i++) {
        uint32_t phys = paging_unmap(USER_STACK_TOP - (i + 1) * PAGE_SIZE);
        if (phys) pmm_free_frame(phys);
    }
    user_code_pages = 0;
    user_busy = false;
    irq_restore(f);
}

/*
 * System calls receive pointers from user code. The kernel must never trust
 * them: a pointer into unmapped memory would crash the kernel itself. So we
 * check, page by page, that the whole range is user memory.
 */
bool user_range_ok(uint32_t ptr, uint32_t len) {
    if (len == 0) return true;
    uint32_t end = ptr + len;
    if (end < ptr) return false;   /* wrapped around */
    if (ptr < USER_BASE || end > USER_STACK_TOP) return false;

    for (uint32_t page = ptr & ~(PAGE_SIZE - 1); page < end; page += PAGE_SIZE) {
        if (!paging_is_user_mapped(page)) return false;
    }
    return true;
}
