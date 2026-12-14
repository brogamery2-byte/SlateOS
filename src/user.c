/*
 * SlateOS user programs: loading them and starting them.
 *
 * Programs are ELF files in the file system (the ones that come with the
 * system are in /bin on the initial ramdisk). To run one, we read the file,
 * create a new address space, let the ELF loader (elf.c) put the program into
 * it, add a stack with the command line arguments on it, and start a task that
 * jumps to ring 3 at the program's entry point.
 *
 * Every process gets its own address space, so any number of programs can run
 * at once, even though all of them are linked to the same addresses.
 */
#include "user.h"
#include "elf.h"
#include "mem.h"
#include "task.h"
#include "cpu.h"
#include "vfs.h"
#include "kstring.h"

extern void enter_user_mode(uint32_t entry, uint32_t user_stack);   /* switch.s */

#define MAX_ARGS    8     /* including argv[0] */
#define ARG_MAX_LEN 63    /* longer arguments are cut off */

/* "ls" becomes "/bin/ls"; a name that starts with a slash is already a path. */
static bool program_path(const char *name, char *path) {
    uint32_t n = (uint32_t)strlen(name);
    if (n == 0) return false;

    if (name[0] == '/') {
        if (n >= VFS_PATH_MAX) return false;
        memcpy(path, name, n + 1);
        return true;
    }
    if (n + 6 > VFS_PATH_MAX) return false;
    memcpy(path, "/bin/", 5);
    memcpy(path + 5, name, n + 1);
    return true;
}

int user_read_program(const char *name, uint8_t **image, uint32_t *size) {
    char path[VFS_PATH_MAX];
    if (!program_path(name, path)) return VFS_ENOENT;
    return vfs_read_file(path, image, size);
}

/* Runs inside the new task, in kernel mode, and never comes back. It jumps to ring 3 where the task says. */
static void user_task_entry(void *arg) {
    (void)arg;
    struct task *t = task_current();
    enter_user_mode(t->user_entry, t->user_sp);
}

/* Map one fresh, zeroed page into the address space. Returns the frame, or 0 if out of memory. */
static uint32_t map_zero_page(uint32_t aspace, uint32_t virt) {
    uint32_t frame = pmm_alloc_frame();
    if (!frame) return 0;

    uint8_t *dst = (uint8_t *)frame;
    for (uint32_t i = 0; i < PAGE_SIZE; i++) dst[i] = 0;

    if (!aspace_map(aspace, virt, frame, PAGE_USER | PAGE_WRITE)) {
        pmm_free_frame(frame);
        return 0;
    }
    return frame;
}

/*
 * Put the command line on the program's stack, the way Unix does:
 *
 *     higher addresses   the argument strings
 *                        argv[argc] = NULL
 *                        argv[1], ... argv[argc-1]  (pointers to the strings)
 *                        argv[0]
 *     stack pointer ->   argc
 *
 * page is the frame of the top stack page, page_va the address it has in the
 * user's address space. Returns the stack pointer the program starts with.
 */
static uint32_t build_args(uint8_t *page, uint32_t page_va, const char *name, const char *args) {
    const char *src[MAX_ARGS];
    uint32_t len[MAX_ARGS];
    uint32_t argc = 0;

    src[argc] = name;
    len[argc] = (uint32_t)strlen(name);
    argc++;

    const char *p = args ? args : "";
    while (*p && argc < MAX_ARGS) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ' ') p++;
        src[argc] = start;
        len[argc] = (uint32_t)(p - start);
        argc++;
    }

    uint32_t pos = PAGE_SIZE;   /* we fill the page from its end downward */
    uint32_t arg_va[MAX_ARGS];
    for (uint32_t i = 0; i < argc; i++) {
        uint32_t n = len[i] > ARG_MAX_LEN ? ARG_MAX_LEN : len[i];
        pos -= n + 1;
        for (uint32_t j = 0; j < n; j++) page[pos + j] = (uint8_t)src[i][j];
        page[pos + n] = 0;
        arg_va[i] = page_va + pos;
    }

    pos &= ~3u;
    pos -= 4 * (argc + 2);   /* argc, argv[0] to argv[argc-1], and the NULL at the end */
    uint32_t *slot = (uint32_t *)(page + pos);
    slot[0] = argc;
    for (uint32_t i = 0; i < argc; i++) slot[1 + i] = arg_va[i];
    slot[1 + argc] = 0;

    return page_va + pos;
}

bool user_build_image(uint32_t aspace, const uint8_t *image, uint32_t size,
                      const char *name, const char *args, uint32_t *entry, uint32_t *sp) {
    /* the program itself: code, data and bss, from the ELF file */
    if (!elf_load(image, size, aspace, entry)) return false;

    /* the stack: empty zeroed pages just below USER_STACK_TOP */
    uint32_t top_frame = 0;
    for (uint32_t i = 0; i < USER_STACK_PAGES; i++) {
        uint32_t frame = map_zero_page(aspace, USER_STACK_TOP - (i + 1) * PAGE_SIZE);
        if (!frame) return false;
        if (i == 0) top_frame = frame;
    }

    *sp = build_args((uint8_t *)top_frame, USER_STACK_TOP - PAGE_SIZE, name, args);
    return true;
}

/* The name for the task: the last part of the path. */
static const char *base_name(const char *path) {
    const char *last = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/' && p[1]) last = p + 1;
    }
    return last;
}

enum user_result user_run(const char *name, const char *args, uint32_t *task_id) {
    char path[VFS_PATH_MAX];
    if (!program_path(name, path)) return USER_NO_SUCH_PROGRAM;

    uint32_t f = irq_save();   /* the heap and the page tables must not change under us */

    uint8_t *image = 0;
    uint32_t size = 0;
    int r = vfs_read_file(path, &image, &size);
    if (r < 0) {
        irq_restore(f);
        return r == VFS_ENOSPC ? USER_NO_MEMORY : USER_NO_SUCH_PROGRAM;
    }
    if (!elf_check(image, size)) {
        kfree(image);
        irq_restore(f);
        return USER_BAD_EXECUTABLE;
    }

    uint32_t aspace = aspace_create();
    if (!aspace) {
        kfree(image);
        irq_restore(f);
        return USER_NO_MEMORY;
    }

    const char *short_name = base_name(path);
    uint32_t entry = 0, sp = 0;
    bool ok = user_build_image(aspace, image, size, short_name, args, &entry, &sp);
    kfree(image);   /* the loader has copied what it needs */

    uint32_t id = TASK_INVALID;
    if (ok) id = task_create_user(short_name, user_task_entry, 0, aspace, entry, sp, USER_HEAP_BASE);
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
 * sbrk: the heap of a user program is a stretch of memory starting at
 * USER_HEAP_BASE. Its end (the "program break") only moves up. When it moves
 * past a page boundary, the kernel maps fresh zeroed pages. Memory allocators
 * such as malloc are built on this one call.
 */
uint32_t user_sbrk(int32_t increment) {
    struct task *t = task_current();
    uint32_t old = t->brk;
    if (increment == 0) return old;
    if (increment < 0) return (uint32_t)-1;   /* shrinking is not supported yet */

    uint32_t new_brk = old + (uint32_t)increment;
    if (new_brk < old || new_brk > USER_HEAP_LIMIT) return (uint32_t)-1;

    /* pages up to the one holding the old break are already mapped */
    uint32_t first = (old + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    uint32_t last = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    for (uint32_t page = first; page < last; page += PAGE_SIZE) {
        if (!map_zero_page(t->pagedir, page)) {
            t->brk = page > old ? page : old;   /* keep what we did map */
            return (uint32_t)-1;
        }
    }

    t->brk = new_brk;
    return old;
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
    if (ptr < USER_BASE || end > USER_HEAP_LIMIT) return false;

    for (uint32_t page = ptr & ~(PAGE_SIZE - 1); page < end; page += PAGE_SIZE) {
        if (!paging_is_user_mapped(page)) return false;
    }
    return true;
}

/* Copy a zero-terminated string from user memory, checking each page we touch. */
bool user_copy_string(uint32_t ptr, char *dst, uint32_t max) {
    for (uint32_t i = 0; i < max; i++) {
        uint32_t addr = ptr + i;
        if (addr < ptr) return false;
        if (i == 0 || (addr & (PAGE_SIZE - 1)) == 0) {
            if (!user_range_ok(addr, 1)) return false;
        }
        char c = *(const char *)addr;
        dst[i] = c;
        if (c == 0) return true;
    }
    return false;   /* too long: no end marker within max characters */
}
