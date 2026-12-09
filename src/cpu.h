#ifndef SLATEOS_CPU_H
#define SLATEOS_CPU_H

#include <stdint.h>

/* Turn interrupts off and return the old flags, so these calls can be nested. */
static inline uint32_t irq_save(void) {
    uint32_t flags;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

/* Put the flags back as irq_save found them (interrupts on only if they were on). */
static inline void irq_restore(uint32_t flags) {
    __asm__ volatile("push %0; popf" : : "r"(flags) : "memory", "cc");
}

#endif
