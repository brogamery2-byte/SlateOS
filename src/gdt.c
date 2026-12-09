/*
 * SlateOS segments: the GDT and the TSS.
 *
 * Index  Selector  Use
 *   0    0x00      null
 *   1    0x08      kernel code (ring 0)
 *   2    0x10      kernel data (ring 0)
 *   3    0x18      user code   (ring 3, used as 0x1B)
 *   4    0x20      user data   (ring 3, used as 0x23)
 *   5    0x28      task state segment (TSS)
 */
#include "gdt.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  gran;
    uint8_t  base_high;
} __attribute__((packed));

struct dt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/*
 * The TSS is a structure the CPU reads. We only use two fields: ss0 and esp0,
 * the stack to switch to when an interrupt or system call arrives from user mode.
 */
struct tss {
    uint32_t prev_tss, esp0, ss0, esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs, ldt;
    uint16_t trap, iomap_base;
} __attribute__((packed));

static struct gdt_entry gdt[6];
static struct dt_ptr gdt_ptr;
static struct tss tss;

extern void gdt_flush(uint32_t ptr);   /* interrupt.s */

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].base_low  = base & 0xFFFF;
    gdt[i].base_mid  = (base >> 16) & 0xFF;
    gdt[i].base_high = (base >> 24) & 0xFF;
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].gran      = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].access    = access;
}

void gdt_init(void) {
    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base  = (uint32_t)&gdt;

    gdt_set(0, 0, 0, 0, 0);                    /* null descriptor */
    gdt_set(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);     /* kernel code */
    gdt_set(2, 0, 0xFFFFFFFF, 0x92, 0xCF);     /* kernel data */
    gdt_set(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);     /* user code: same as kernel code but ring 3 */
    gdt_set(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);     /* user data: same as kernel data but ring 3 */

    tss.ss0 = 0x10;                            /* kernel data segment */
    tss.esp0 = 0;                              /* set by the scheduler for every task */
    tss.iomap_base = sizeof(tss);              /* no I/O permission bitmap: user code can't use ports */
    gdt_set(5, (uint32_t)&tss, sizeof(tss) - 1, 0x89, 0x00);   /* 0x89 = available 32-bit TSS */

    gdt_flush((uint32_t)&gdt_ptr);
    __asm__ volatile("ltr %%ax" : : "a"(0x28));   /* tell the CPU where the TSS is */
}

void tss_set_kernel_stack(uint32_t esp0) {
    tss.esp0 = esp0;
}
