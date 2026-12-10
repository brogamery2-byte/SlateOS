/*
 * SlateOS memory management
 *
 *   1. physical memory manager (PMM): a bitmap of 4 KiB frames
 *   2. paging: the kernel's address space, plus one address space per user process
 *   3. kernel heap: kmalloc / kfree on top of the two above
 */
#include "mem.h"

#define MULTIBOOT_MAGIC 0x2BADB002u

/* ---------- physical memory manager ---------- */

#define PMM_LIMIT      0x40000000u               /* manage the first 1 GiB */
#define PMM_MAX_FRAMES (PMM_LIMIT / PAGE_SIZE)

extern char kernel_start[];   /* from linker.ld */
extern char kernel_end[];

static uint32_t frame_bitmap[PMM_MAX_FRAMES / 32];   /* bit set = frame is used */
static uint32_t free_frames = 0;
static uint32_t total_frames = 0;
static uint32_t highest_frame = 0;   /* one past the last usable frame */
static uint32_t hint = 0;            /* bitmap word to start searching from */

static void frame_set_used(uint32_t f) { frame_bitmap[f / 32] |= (1u << (f % 32)); }
static void frame_set_free(uint32_t f) { frame_bitmap[f / 32] &= ~(1u << (f % 32)); }
static bool frame_used(uint32_t f)     { return (frame_bitmap[f / 32] >> (f % 32)) & 1u; }

/* Mark the memory from base up to end as usable. Only whole frames count. */
static void add_region(uint32_t base, uint32_t end) {
    if (base >= PMM_LIMIT) return;
    if (end > PMM_LIMIT) end = PMM_LIMIT;
    uint32_t first = (base + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t last = end / PAGE_SIZE;
    for (uint32_t f = first; f < last; f++) {
        if (frame_used(f)) {
            frame_set_free(f);
            free_frames++;
        }
    }
    if (last > highest_frame) highest_frame = last;
}

/* Mark the memory from start up to end as in use (any frame it touches). */
static void reserve(uint32_t start, uint32_t end) {
    if (start >= PMM_LIMIT) return;
    if (end > PMM_LIMIT) end = PMM_LIMIT;
    uint32_t first = start / PAGE_SIZE;
    uint32_t last = (end + PAGE_SIZE - 1) / PAGE_SIZE;
    for (uint32_t f = first; f < last; f++) {
        if (!frame_used(f)) {
            frame_set_used(f);
            free_frames--;
        }
    }
}

bool pmm_init(uint32_t magic, const uint32_t *mbi) {
    /* Start with every frame marked used, then free what the bootloader says is RAM. */
    for (uint32_t i = 0; i < PMM_MAX_FRAMES / 32; i++) frame_bitmap[i] = 0xFFFFFFFFu;
    free_frames = 0;
    highest_frame = 0;

    if (magic != MULTIBOOT_MAGIC) return false;

    uint32_t flags = mbi[0];
    if (flags & (1u << 6)) {
        /* Full memory map: a list of entries (size, base, length, type). */
        uint32_t mmap_len = mbi[11];
        uint32_t mmap_addr = mbi[12];
        uint32_t p = mmap_addr;
        uint32_t end = mmap_addr + mmap_len;
        while (p < end) {
            const uint32_t *e = (const uint32_t *)p;
            uint32_t size = e[0];
            if (size < 20) break;
            uint32_t base_lo = e[1], base_hi = e[2];
            uint32_t len_lo = e[3], len_hi = e[4];
            uint32_t type = e[5];   /* 1 = usable RAM */
            p += size + 4;

            if (type != 1 || base_hi != 0) continue;
            uint32_t end32 = base_lo + len_lo;
            if (len_hi != 0 || end32 < base_lo) end32 = 0xFFFFFFFFu;
            add_region(base_lo, end32);
        }
        reserve(mmap_addr, mmap_addr + mmap_len);
    } else if (flags & 1u) {
        /* Only the simple numbers: memory above 1 MiB, in KiB. */
        uint32_t upper = mbi[2];
        if (upper > 1048576u) upper = 1048576u;
        add_region(0x100000u, 0x100000u + upper * 1024u);
    } else {
        return false;
    }

    /* Never hand out: the first MiB, the kernel itself, the bootloader's info. */
    reserve(0, 0x100000u);
    reserve((uint32_t)kernel_start, (uint32_t)kernel_end);
    reserve((uint32_t)mbi, (uint32_t)mbi + 128);

    total_frames = free_frames;
    return free_frames > 0;
}

uint32_t pmm_alloc_frame(void) {
    uint32_t words = (highest_frame + 31) / 32;
    if (words == 0) return 0;
    for (uint32_t n = 0; n < words; n++) {
        uint32_t w = (hint + n) % words;
        if (frame_bitmap[w] == 0xFFFFFFFFu) continue;
        for (uint32_t bit = 0; bit < 32; bit++) {
            uint32_t f = w * 32 + bit;
            if (f >= highest_frame) break;
            if (!frame_used(f)) {
                frame_set_used(f);
                free_frames--;
                hint = w;
                return f * PAGE_SIZE;
            }
        }
    }
    return 0;
}

void pmm_free_frame(uint32_t addr) {
    if (addr < 0x100000u || addr >= PMM_LIMIT) return;   /* not ours to free */
    uint32_t f = addr / PAGE_SIZE;
    if (!frame_used(f)) return;                          /* already free */
    frame_set_free(f);
    free_frames++;
    if (f / 32 < hint) hint = f / 32;
}

uint32_t pmm_free_frames(void)  { return free_frames; }
uint32_t pmm_total_frames(void) { return total_frames; }
uint32_t pmm_limit(void)        { return highest_frame * PAGE_SIZE; }

/* ---------- paging and address spaces ---------- */

static uint32_t page_directory[1024] __attribute__((aligned(4096)));   /* the kernel's own address space */
static uint32_t current_pd = 0;    /* physical address of the page directory that is loaded now */
static bool paging_on = false;

static void zero_page(uint32_t *p) {
    for (uint32_t i = 0; i < 1024; i++) p[i] = 0;
}

/*
 * Map the page at virtual address virt to the frame at physical address phys,
 * in the address space whose page directory is pd. Creates the page table if
 * it does not exist yet. Page tables live in frames taken from the PMM, which
 * are identity-mapped in every address space, so we can write to them directly.
 *
 * For user mode to reach a page, the "user" flag must be set on both the page
 * table entry and the page directory entry above it.
 */
static bool map_in(uint32_t *pd, uint32_t virt, uint32_t phys, uint32_t flags) {
    uint32_t pdi = virt >> 22;
    uint32_t pti = (virt >> 12) & 0x3FF;

    if (!(pd[pdi] & PAGE_PRESENT)) {
        uint32_t frame = pmm_alloc_frame();
        if (!frame) return false;
        zero_page((uint32_t *)frame);
        pd[pdi] = frame | PAGE_PRESENT | PAGE_WRITE;
    }
    if (flags & PAGE_USER) pd[pdi] |= PAGE_USER;

    uint32_t *table = (uint32_t *)(pd[pdi] & 0xFFFFF000u);
    table[pti] = (phys & 0xFFFFF000u) | (flags & 0xFFFu) | PAGE_PRESENT;

    if (paging_on) __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return true;
}

bool paging_map(uint32_t virt, uint32_t phys, uint32_t flags) {
    return map_in(page_directory, virt, phys, flags);
}

bool aspace_map(uint32_t aspace, uint32_t virt, uint32_t phys, uint32_t flags) {
    return map_in(aspace ? (uint32_t *)aspace : page_directory, virt, phys, flags);
}

/*
 * Create the page tables for a range of kernel addresses right away, without
 * mapping anything yet. Every user address space gets a copy of the kernel's
 * directory entries when it is created, so kernel page tables that appear
 * later would be missing from the older ones. Creating them up front avoids that.
 */
bool paging_reserve_tables(uint32_t start, uint32_t end) {
    for (uint32_t addr = start; addr < end; addr += 0x400000u) {   /* one table covers 4 MiB */
        uint32_t pdi = addr >> 22;
        if (page_directory[pdi] & PAGE_PRESENT) continue;
        uint32_t frame = pmm_alloc_frame();
        if (!frame) return false;
        zero_page((uint32_t *)frame);
        page_directory[pdi] = frame | PAGE_PRESENT | PAGE_WRITE;
    }
    return true;
}

/* A new address space: empty, except that it shares the kernel's mappings. */
uint32_t aspace_create(void) {
    uint32_t frame = pmm_alloc_frame();
    if (!frame) return 0;
    uint32_t *pd = (uint32_t *)frame;
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t pde = page_directory[i];
        /* copy the kernel's entries: the page tables themselves are shared */
        pd[i] = ((pde & PAGE_PRESENT) && !(pde & PAGE_USER)) ? pde : 0;
    }
    return frame;
}

void paging_switch(uint32_t aspace) {
    if (!paging_on) return;
    uint32_t pd = aspace ? aspace : (uint32_t)page_directory;
    if (pd == current_pd) return;
    current_pd = pd;
    __asm__ volatile("mov %0, %%cr3" : : "r"(pd) : "memory");   /* also flushes the TLB */
}

/* Free everything that belongs to the address space: user pages, user page tables, the directory. */
void aspace_destroy(uint32_t aspace) {
    if (!aspace) return;
    if (current_pd == aspace) paging_switch(0);   /* never free the one in use */

    uint32_t *pd = (uint32_t *)aspace;
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t pde = pd[i];
        if (!(pde & PAGE_PRESENT) || !(pde & PAGE_USER)) continue;   /* kernel entries are shared, not ours */

        uint32_t *table = (uint32_t *)(pde & 0xFFFFF000u);
        for (uint32_t j = 0; j < 1024; j++) {
            if (table[j] & PAGE_PRESENT) pmm_free_frame(table[j] & 0xFFFFF000u);
        }
        pmm_free_frame((uint32_t)table);
        pd[i] = 0;
    }
    pmm_free_frame(aspace);
}

/* True if both the directory entry and the table entry allow user access, in the active address space. */
bool paging_is_user_mapped(uint32_t virt) {
    uint32_t *pd = current_pd ? (uint32_t *)current_pd : page_directory;
    uint32_t pdi = virt >> 22;
    uint32_t pti = (virt >> 12) & 0x3FF;
    uint32_t need = PAGE_PRESENT | PAGE_USER;

    if ((pd[pdi] & need) != need) return false;
    uint32_t *table = (uint32_t *)(pd[pdi] & 0xFFFFF000u);
    return (table[pti] & need) == need;
}

bool paging_init(void) {
    uint32_t limit = pmm_limit();

    /* Identity map: virtual address == physical address, for all RAM.
       Page 0 stays unmapped so that a null pointer causes a page fault. */
    for (uint32_t addr = PAGE_SIZE; addr < limit; addr += PAGE_SIZE) {
        if (!paging_map(addr, addr, PAGE_WRITE)) return false;
    }

    current_pd = (uint32_t)page_directory;
    __asm__ volatile("mov %0, %%cr3" : : "r"(current_pd) : "memory");
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u;   /* PG bit: turn paging on */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    paging_on = true;
    return true;
}

/* ---------- kernel heap ---------- */

#define HEAP_START   0xD0000000u   /* virtual addresses, far from the identity map */
#define HEAP_MAX     0xD1000000u   /* the heap can grow up to 16 MiB */
#define HEAP_INITIAL (60u * 1024u)
#define HEAP_MAGIC   0xB10CB10Cu

/* Every allocation is preceded by one of these. Blocks form a list in address order. */
struct hblock {
    uint32_t magic;
    uint32_t size;          /* bytes of payload after the header */
    uint32_t free;
    struct hblock *next;
};

_Static_assert(sizeof(struct hblock) == 16, "heap header must be 16 bytes");
#define HDR ((uint32_t)sizeof(struct hblock))

static struct hblock *heap_head = 0;
static struct hblock *heap_tail = 0;
static uint32_t heap_end = HEAP_START;   /* first address not yet mapped */

/* Map more pages at the end of the heap and add them as free space. */
static bool heap_grow(uint32_t need) {
    uint32_t old_end = heap_end;
    uint32_t pages = (need + HDR + PAGE_SIZE - 1) / PAGE_SIZE;

    for (uint32_t i = 0; i < pages; i++) {
        if (heap_end + PAGE_SIZE > HEAP_MAX) break;
        uint32_t frame = pmm_alloc_frame();
        if (!frame) break;
        if (!paging_map(heap_end, frame, PAGE_WRITE)) {
            pmm_free_frame(frame);
            break;
        }
        heap_end += PAGE_SIZE;
    }

    uint32_t grown = heap_end - old_end;
    if (grown == 0) return false;

    if (heap_tail && heap_tail->free) {
        heap_tail->size += grown;   /* the free block at the end just gets bigger */
    } else {
        struct hblock *b = (struct hblock *)old_end;
        b->magic = HEAP_MAGIC;
        b->size = grown - HDR;
        b->free = 1;
        b->next = 0;
        if (heap_tail) heap_tail->next = b;
        else heap_head = b;
        heap_tail = b;
    }
    return true;
}

bool heap_init(void) {
    heap_head = heap_tail = 0;
    heap_end = HEAP_START;
    /* all of the heap's page tables must exist before the first user address
       space is created, so that every address space can see the whole heap */
    if (!paging_reserve_tables(HEAP_START, HEAP_MAX)) return false;
    return heap_grow(HEAP_INITIAL);
}

void *kmalloc(uint32_t size) {
    if (size == 0) return 0;
    size = (size + 15u) & ~15u;   /* keep every payload 16-byte aligned */

    for (;;) {
        /* first fit: take the first free block that is big enough */
        for (struct hblock *b = heap_head; b; b = b->next) {
            if (!b->free || b->size < size) continue;

            if (b->size >= size + HDR + 16) {   /* split off the unused rest */
                struct hblock *rest = (struct hblock *)((uint8_t *)(b + 1) + size);
                rest->magic = HEAP_MAGIC;
                rest->size = b->size - size - HDR;
                rest->free = 1;
                rest->next = b->next;
                b->size = size;
                b->next = rest;
                if (heap_tail == b) heap_tail = rest;
            }
            b->free = 0;
            return (void *)(b + 1);
        }
        if (!heap_grow(size)) return 0;   /* out of memory */
    }
}

static uint32_t bad_frees = 0;

void kfree(void *p) {
    if (!p) return;
    struct hblock *b = (struct hblock *)p - 1;
    if ((uint32_t)b < HEAP_START || (uint32_t)b >= heap_end ||
        b->magic != HEAP_MAGIC || b->free) {
        bad_frees++;   /* not a live heap pointer, or freed twice */
        return;
    }
    b->free = 1;

    /* merge neighbouring free blocks so the heap does not fragment */
    for (struct hblock *c = heap_head; c && c->next; ) {
        if (c->free && c->next->free) {
            struct hblock *gone = c->next;
            c->size += HDR + gone->size;
            c->next = gone->next;
            if (heap_tail == gone) heap_tail = c;
        } else {
            c = c->next;
        }
    }
}

void heap_stats(uint32_t *used_bytes, uint32_t *used_blocks, uint32_t *mapped_bytes) {
    uint32_t bytes = 0, blocks = 0;
    for (struct hblock *b = heap_head; b; b = b->next) {
        if (!b->free) {
            bytes += b->size;
            blocks++;
        }
    }
    *used_bytes = bytes;
    *used_blocks = blocks;
    *mapped_bytes = heap_end - HEAP_START;
}

/* ---------- self-test ---------- */

bool memory_selftest(void) {
    /* frames: allocate two, free them, the count must come back */
    uint32_t before = pmm_free_frames();
    uint32_t f1 = pmm_alloc_frame();
    uint32_t f2 = pmm_alloc_frame();
    if (!f1 || !f2 || f1 == f2) return false;
    pmm_free_frame(f1);
    pmm_free_frame(f2);
    if (pmm_free_frames() != before) return false;

    /* heap: three allocations must not overlap and must keep their contents */
    uint8_t *a = kmalloc(100);
    uint8_t *b = kmalloc(5000);
    uint8_t *c = kmalloc(32);
    if (!a || !b || !c || a == b || b == c || a == c) return false;
    for (uint32_t i = 0; i < 100; i++) a[i] = 0xA1;
    for (uint32_t i = 0; i < 5000; i++) b[i] = 0xB2;
    for (uint32_t i = 0; i < 32; i++) c[i] = 0xC3;
    for (uint32_t i = 0; i < 100; i++) if (a[i] != 0xA1) return false;
    for (uint32_t i = 0; i < 5000; i++) if (b[i] != 0xB2) return false;
    for (uint32_t i = 0; i < 32; i++) if (c[i] != 0xC3) return false;
    kfree(b);
    kfree(a);
    kfree(c);

    /* after freeing, the blocks merge, so one larger block fits */
    uint8_t *d = kmalloc(6000);
    if (!d) return false;
    kfree(d);

    uint32_t used, blocks, mapped_before, mapped_after;
    heap_stats(&used, &blocks, &mapped_before);
    if (blocks != 0) return false;

    /* a big allocation forces the heap to map new pages */
    uint8_t *big = kmalloc(200u * 1024u);
    if (!big) return false;
    big[0] = 1;
    big[200u * 1024u - 1] = 2;
    kfree(big);
    heap_stats(&used, &blocks, &mapped_after);
    if (mapped_after <= mapped_before || blocks != 0) return false;

    return bad_frees == 0;
}
