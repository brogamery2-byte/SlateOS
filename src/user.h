#ifndef SLATEOS_USER_H
#define SLATEOS_USER_H

#include <stdint.h>
#include <stdbool.h>

/* Where user programs live. Every process has this same layout, in its own address space. */
#define USER_BASE           0x40000000u   /* programs are linked to start here */
#define USER_STACK_TOP      0x40100000u   /* the stack grows down from here */
#define USER_STACK_PAGES    4u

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

/* Load the named program into a new address space and start it as a new task. */
enum user_result user_run(const char *name, uint32_t *task_id);

/* Is [ptr, ptr+len) entirely inside memory that the running user program may touch? */
bool user_range_ok(uint32_t ptr, uint32_t len);

/* For listing the available programs. Returns 0 past the end. */
const char *user_program_name(uint32_t index);

/* Find the ELF file of a program. */
bool user_program_image(const char *name, const uint8_t **image, uint32_t *size);

#endif
