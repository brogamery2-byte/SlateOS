#ifndef SLATEOS_MEM_H
#define SLATEOS_MEM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PAGE_SIZE    4096u
#define PAGE_PRESENT 0x1u
#define PAGE_WRITE   0x2u
#define PAGE_USER    0x4u   /* user mode (ring 3) may access the page */

/* Physical memory manager: hands out 4 KiB frames. Manages the first 1 GiB. */
bool     pmm_init(uint32_t magic, const uint32_t *mbi);
uint32_t pmm_alloc_frame(void);          /* returns a physical address, or 0 if none left */
void     pmm_free_frame(uint32_t addr);
uint32_t pmm_free_frames(void);
uint32_t pmm_total_frames(void);         /* usable frames at boot */
uint32_t pmm_limit(void);                /* end of the highest usable memory */

/*
 * Paging: virtual memory.
 *
 * An "address space" is a page directory. The kernel has its own. Every user
 * process gets one more, and each of those contains a copy of the kernel's
 * entries, so the kernel is visible (but off limits) in all of them.
 * Addresses of address spaces are physical addresses of their page directory.
 * Address space 0 always means the kernel's own.
 */
bool     paging_init(void);
bool     paging_map(uint32_t virt, uint32_t phys, uint32_t flags);   /* in the kernel's address space */
bool     paging_reserve_tables(uint32_t start, uint32_t end);        /* create the page tables for a kernel range now */
uint32_t aspace_create(void);                                         /* a new, empty user address space, or 0 */
bool     aspace_map(uint32_t aspace, uint32_t virt, uint32_t phys, uint32_t flags);
void     aspace_destroy(uint32_t aspace);                             /* frees all its user pages and tables */
void     paging_switch(uint32_t aspace);                              /* make an address space the active one */
bool     paging_is_user_mapped(uint32_t virt);                        /* can user mode use this page, in the active space? */

/* Kernel heap. */
bool  heap_init(void);
void *kmalloc(uint32_t size);
void  kfree(void *p);
void  heap_stats(uint32_t *used_bytes, uint32_t *used_blocks, uint32_t *mapped_bytes);

/* Exercises the allocator, paging and heap. Returns true if everything works. */
bool memory_selftest(void);

#endif
