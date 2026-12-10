/*
 * SlateOS ELF loader.
 *
 * ELF is the standard file format for executables on Linux and most other
 * Unix-like systems. A file starts with a header, which points to a table of
 * program headers. Each PT_LOAD entry says: take this many bytes from this
 * place in the file, and put them at this address in memory (plus some zeroed
 * memory after them, for the .bss).
 *
 * The kernel must not trust the file: every number in it is checked before it
 * is used (see elf_check).
 */
#include "elf.h"
#include "mem.h"
#include "user.h"

#define IMAGE_PAGES ((USER_IMAGE_LIMIT - USER_BASE) / PAGE_SIZE)

_Static_assert(sizeof(struct elf32_header) == 52, "ELF header must be 52 bytes");
_Static_assert(sizeof(struct elf32_phdr) == 32, "ELF program header must be 32 bytes");

static const struct elf32_phdr *phdr_at(const uint8_t *image, const struct elf32_header *h, uint32_t i) {
    return (const struct elf32_phdr *)(image + h->phoff + i * (uint32_t)h->phentsize);
}

bool elf_check(const uint8_t *image, uint32_t size) {
    if (size < sizeof(struct elf32_header)) return false;
    const struct elf32_header *h = (const struct elf32_header *)image;

    /* the magic number, then: 32-bit, little endian, version 1 */
    if (h->ident[0] != 0x7F || h->ident[1] != 'E' || h->ident[2] != 'L' || h->ident[3] != 'F') return false;
    if (h->ident[4] != 1 || h->ident[5] != 1 || h->ident[6] != 1) return false;

    /* an executable for an Intel 386 or later */
    if (h->type != 2 || h->machine != 3 || h->version != 1) return false;

    /* the program header table must exist and lie inside the file */
    if (h->phentsize != sizeof(struct elf32_phdr)) return false;
    if (h->phnum == 0 || h->phnum > 16) return false;
    uint32_t table_bytes = (uint32_t)h->phnum * h->phentsize;
    if (h->phoff > size || table_bytes > size - h->phoff) return false;

    bool any_load = false;
    bool entry_ok = false;
    for (uint32_t i = 0; i < h->phnum; i++) {
        const struct elf32_phdr *p = phdr_at(image, h, i);
        if (p->type != PT_LOAD || p->memsz == 0) continue;   /* other kinds are ignored */
        any_load = true;

        /* the bytes to copy must be inside the file, and must fit in the memory */
        if (p->filesz > p->memsz) return false;
        if (p->offset > size || p->filesz > size - p->offset) return false;

        /* the destination must lie entirely in the part of user memory meant for programs.
           This is what keeps a program from asking to be loaded over the kernel. */
        if (p->vaddr < USER_BASE || p->vaddr >= USER_IMAGE_LIMIT) return false;
        if (p->memsz > USER_IMAGE_LIMIT - p->vaddr) return false;

        if (h->entry >= p->vaddr && h->entry - p->vaddr < p->memsz) entry_ok = true;
    }
    return any_load && entry_ok;
}

static void zero_frame(uint8_t *frame) {
    for (uint32_t i = 0; i < PAGE_SIZE; i++) frame[i] = 0;
}

bool elf_load(const uint8_t *image, uint32_t size, uint32_t aspace, uint32_t *entry) {
    if (!elf_check(image, size)) return false;
    const struct elf32_header *h = (const struct elf32_header *)image;

    /* the frame behind each page of the image, so segments that share a page share its frame */
    uint32_t frame_of[IMAGE_PAGES];
    for (uint32_t i = 0; i < IMAGE_PAGES; i++) frame_of[i] = 0;

    for (uint32_t i = 0; i < h->phnum; i++) {
        const struct elf32_phdr *p = phdr_at(image, h, i);
        if (p->type != PT_LOAD || p->memsz == 0) continue;

        /* 1. make sure every page the segment covers exists, zeroed */
        uint32_t first = (p->vaddr - USER_BASE) / PAGE_SIZE;
        uint32_t last = (p->vaddr + p->memsz - 1 - USER_BASE) / PAGE_SIZE;
        for (uint32_t pg = first; pg <= last; pg++) {
            if (frame_of[pg]) continue;
            uint32_t frame = pmm_alloc_frame();
            if (!frame) return false;
            zero_frame((uint8_t *)frame);   /* RAM is identity-mapped in every address space */
            if (!aspace_map(aspace, USER_BASE + pg * PAGE_SIZE, frame, PAGE_USER | PAGE_WRITE)) {
                pmm_free_frame(frame);
                return false;
            }
            frame_of[pg] = frame;
        }

        /* 2. copy the part that comes from the file. The rest stays zero: that is the .bss */
        uint32_t done = 0;
        while (done < p->filesz) {
            uint32_t va = p->vaddr + done;
            uint32_t pg = (va - USER_BASE) / PAGE_SIZE;
            uint32_t in_page = va & (PAGE_SIZE - 1);
            uint32_t n = PAGE_SIZE - in_page;
            if (n > p->filesz - done) n = p->filesz - done;

            uint8_t *dst = (uint8_t *)(frame_of[pg] + in_page);
            for (uint32_t j = 0; j < n; j++) dst[j] = image[p->offset + done + j];
            done += n;
        }
    }

    *entry = h->entry;
    return true;
}
