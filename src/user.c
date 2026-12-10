/*
 * SlateOS user programs: loading them and starting them.
 *
 * The programs are built separately (user/*.c) as ELF executables and
 * embedded in the kernel image (see userprog.s). To run one, we create a new
 * address space, let the ELF loader (elf.c) put the program into it, add a
 * stack, and start a task that jumps to ring 3 at the program's entry point.
 *
 * Every process gets its own address space, so any number of programs can run
 * at once, even though all of them are linked to the same addresses.
 */
#include "user.h"
#include "elf.h"
#include "mem.h"
#include "task.h"
#include "cpu.h"

extern void enter_user_mode(uint32_t entry, uint32_t user_stack);   /* switch.s */

extern const uint8_t user_hello_start[], user_hello_end[];   /* userprog.s */
extern const uint8_t user_evil_start[], user_evil_end[];
extern const uint8_t user_counter_start[], user_counter_end[];

struct user_program {
    const char *name;
    const uint8_t *start;   /* the ELF file */
    const uint8_t *end;
};

static const struct user_program programs[] = {
    { "hello",   user_hello_start,   user_hello_end   },
    { "evil",    user_evil_start,    user_evil_end    },
    { "counter", user_counter_start, user_counter_end },
};

#define NPROGRAMS ((uint32_t)(sizeof(programs) / sizeof(programs[0])))

static bool same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static const struct user_program *find_program(const char *name) {
    for (uint32_t i = 0; i < NPROGRAMS; i++) {
        if (same(name, programs[i].name)) return &programs[i];
    }
    return 0;
}

const char *user_program_name(uint32_t index) {
    return index < NPROGRAMS ? programs[index].name : 0;
}

bool user_program_image(const char *name, const uint8_t **image, uint32_t *size) {
    const struct user_program *prog = find_program(name);
    if (!prog) return false;
    *image = prog->start;
    *size = (uint32_t)(prog->end - prog->start);
    return true;
}

/* Runs inside the new task, in kernel mode, and never comes back. The entry point comes in as the argument. */
static void user_task_entry(void *arg) {
    enter_user_mode((uint32_t)arg, USER_STACK_TOP);
}

/* Map one fresh, zeroed page into the address space. */
static bool map_zero_page(uint32_t aspace, uint32_t virt) {
    uint32_t frame = pmm_alloc_frame();
    if (!frame) return false;

    uint8_t *dst = (uint8_t *)frame;
    for (uint32_t i = 0; i < PAGE_SIZE; i++) dst[i] = 0;

    if (!aspace_map(aspace, virt, frame, PAGE_USER | PAGE_WRITE)) {
        pmm_free_frame(frame);
        return false;
    }
    return true;
}

enum user_result user_run(const char *name, uint32_t *task_id) {
    const struct user_program *prog = find_program(name);
    if (!prog) return USER_NO_SUCH_PROGRAM;

    uint32_t size = (uint32_t)(prog->end - prog->start);
    if (!elf_check(prog->start, size)) return USER_BAD_EXECUTABLE;

    uint32_t f = irq_save();

    uint32_t aspace = aspace_create();
    if (!aspace) {
        irq_restore(f);
        return USER_NO_MEMORY;
    }

    /* the program itself: code, data and bss, from the ELF file */
    uint32_t entry = 0;
    bool ok = elf_load(prog->start, size, aspace, &entry);

    /* the stack: empty zeroed pages just below USER_STACK_TOP */
    for (uint32_t i = 0; ok && i < USER_STACK_PAGES; i++) {
        ok = map_zero_page(aspace, USER_STACK_TOP - (i + 1) * PAGE_SIZE);
    }

    uint32_t id = TASK_INVALID;
    if (ok) id = task_create_user(prog->name, user_task_entry, (void *)entry, aspace);
    if (id == TASK_INVALID) {
        aspace_destroy(aspace);   /* frees everything mapped so far */
        irq_restore(f);
        return USER_NO_MEMORY;
    }

    *task_id = id;
    irq_restore(f);
    return USER_OK;
}

/*
 * System calls receive pointers from user code. The kernel must never trust
 * them: a pointer into unmapped memory would crash the kernel itself. So we
 * check, page by page, that the whole range is user memory of the running
 * process (the page tables checked are the ones that are active right now).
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
