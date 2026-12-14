#ifndef SLATEOS_USER_H
#define SLATEOS_USER_H

#include <stdint.h>
#include <stdbool.h>

/*
 * The layout of a user process. Every process has this same layout, in its own address space.
 *
 *   0x40000000  the program: code, data and bss (an ELF executable, linked to start here)
 *   ..........  (unmapped gap, then a guard page)
 *   0x40100000  top of the stack, which grows down (16 KiB)
 *   0x40200000  the heap, which grows up through the sbrk system call (up to 6 MiB)
 *   0x40800000  end of user memory
 */
#define USER_BASE           0x40000000u
#define USER_STACK_TOP      0x40100000u
#define USER_STACK_PAGES    4u
#define USER_HEAP_BASE      0x40200000u
#define USER_HEAP_LIMIT     0x40800000u

/* A program's code, data and bss must end below this address. The page just
   under the stack is left unmapped on purpose: running off the end of the
   stack hits it and causes a page fault instead of silently corrupting data. */
#define USER_IMAGE_LIMIT    (USER_STACK_TOP - (USER_STACK_PAGES + 1) * 4096u)

enum user_result {
    USER_OK,
    USER_NO_SUCH_PROGRAM,
    USER_BAD_EXECUTABLE,   /* the file is not a valid ELF executable for SlateOS */
    USER_NO_MEMORY
};

/*
 * Load a program from a file and start it as a new task. name is either a
 * plain name ("ls", which means /bin/ls) or a path ("/home/tool").
 * args is the rest of the command line ("alpha beta"), split at spaces into
 * argv[1], argv[2], ... The program's name becomes argv[0].
 */
enum user_result user_run(const char *name, const char *args, uint32_t *task_id);

/*
 * Put a program into an address space: the program from its ELF file, a stack,
 * and the command line on the stack. Returns where to start and what stack
 * pointer to start with. Used to start programs, and by exec.
 */
bool user_build_image(uint32_t aspace, const uint8_t *image, uint32_t size,
                      const char *name, const char *args, uint32_t *entry, uint32_t *sp);

/* Read a program's file into memory (kmalloc, free it with kfree). 0 or a negative VFS error. */
int user_read_program(const char *name, uint8_t **image, uint32_t *size);

/* The sbrk system call: move the end of the running program's heap. Returns the old end, or -1. */
uint32_t user_sbrk(int32_t increment);

/* Is [ptr, ptr+len) entirely inside memory that the running user program may touch? */
bool user_range_ok(uint32_t ptr, uint32_t len);

/* Copy a string out of user memory, safely. False if it is not all in user memory or too long. */
bool user_copy_string(uint32_t ptr, char *dst, uint32_t max);

#endif
