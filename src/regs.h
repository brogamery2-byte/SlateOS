#ifndef SLATEOS_REGS_H
#define SLATEOS_REGS_H

#include <stdint.h>

/*
 * The registers saved when an interrupt, an exception or a system call enters
 * the kernel (see isr_common in interrupt.s). The order matters: it is the
 * order they are pushed on the stack. For a system call from a user program
 * this is the program's own state, which fork copies and exec changes.
 */
struct regs {
    uint32_t gs, fs, es, ds;                           /* pushed by isr_common */
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;   /* pushed by pusha */
    uint32_t int_no, err_code;                         /* pushed by the stub */
    uint32_t eip, cs, eflags;                          /* pushed by the CPU */
    uint32_t useresp, ss;                              /* pushed by the CPU, only if it came from user mode */
};

#endif
