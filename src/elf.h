#ifndef SLATEOS_ELF_H
#define SLATEOS_ELF_H

#include <stdint.h>
#include <stdbool.h>

/* The two structures at the start of every 32-bit ELF executable. */

struct elf32_header {
    uint8_t  ident[16];   /* 0x7F 'E' 'L' 'F', then class, byte order, version... */
    uint16_t type;        /* 2 = executable */
    uint16_t machine;     /* 3 = Intel 386 */
    uint32_t version;
    uint32_t entry;       /* address of the first instruction */
    uint32_t phoff;       /* where the program header table starts in the file */
    uint32_t shoff;       /* where the section header table starts (we don't use sections) */
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;   /* size of one program header */
    uint16_t phnum;       /* how many program headers */
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} __attribute__((packed));

/* One program header describes one piece of the file to put into memory. */
struct elf32_phdr {
    uint32_t type;        /* 1 = PT_LOAD: load this into memory */
    uint32_t offset;      /* where the bytes are in the file */
    uint32_t vaddr;       /* where they go in the program's memory */
    uint32_t paddr;
    uint32_t filesz;      /* how many bytes come from the file */
    uint32_t memsz;       /* how big it is in memory (bigger than filesz: the rest is zeroed, that's .bss) */
    uint32_t flags;       /* 1 = execute, 2 = write, 4 = read */
    uint32_t align;
} __attribute__((packed));

#define PT_LOAD 1

/*
 * Is this a valid ELF executable that is safe to load as a user program?
 * Looks only at the file, allocates nothing.
 */
bool elf_check(const uint8_t *image, uint32_t size);

/*
 * Load the executable into an address space: allocate frames, map them with
 * the user flag, copy the file contents in and zero the rest. On success the
 * program's entry point is stored in *entry. On failure the caller must
 * destroy the address space, which frees whatever was mapped so far.
 */
bool elf_load(const uint8_t *image, uint32_t size, uint32_t aspace, uint32_t *entry);

#endif
