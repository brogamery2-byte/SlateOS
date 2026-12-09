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

/* Paging: virtual memory. */
bool     paging_init(void);
bool     paging_map(uint32_t virt, uint32_t phys, uint32_t flags);
uint32_t paging_unmap(uint32_t virt);              /* returns the frame that was mapped, or 0 */
bool     paging_is_user_mapped(uint32_t virt);     /* can user mode access this page? */

/* Kernel heap. */
bool  heap_init(void);
void *kmalloc(uint32_t size);
void  kfree(void *p);
void  heap_stats(uint32_t *used_bytes, uint32_t *used_blocks, uint32_t *mapped_bytes);

/* Exercises the allocator, paging and heap. Returns true if everything works. */
bool memory_selftest(void);

#endif
