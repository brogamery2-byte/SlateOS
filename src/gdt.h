#ifndef SLATEOS_GDT_H
#define SLATEOS_GDT_H

#include <stdint.h>

/* Segment selectors. The low 2 bits of a selector are the privilege level it is used at. */
#define SEL_KERNEL_CODE 0x08
#define SEL_KERNEL_DATA 0x10
#define SEL_USER_CODE   0x1B   /* 0x18 with privilege level 3 */
#define SEL_USER_DATA   0x23   /* 0x20 with privilege level 3 */

void gdt_init(void);

/* Where the CPU puts the stack pointer when an interrupt arrives from user mode. */
void tss_set_kernel_stack(uint32_t esp0);

#endif
