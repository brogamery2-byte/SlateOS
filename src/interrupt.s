/* SlateOS interrupt plumbing: GDT and IDT loaders and the interrupt entry stubs. */

.section .text

/* void gdt_flush(uint32_t gdt_ptr): load the new GDT and reload every segment register. */
.global gdt_flush
gdt_flush:
    mov 4(%esp), %eax
    lgdt (%eax)
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    ljmp $0x08, $gdt_flush_done
gdt_flush_done:
    ret

/* void idt_flush(uint32_t idt_ptr): load the new IDT. */
.global idt_flush
idt_flush:
    mov 4(%esp), %eax
    lidt (%eax)
    ret

/* A table with the address of every stub below. The STUB macro appends to it. */
.data 1
.global isr_stub_table
isr_stub_table:
.text

/*
 * One entry stub per interrupt vector.
 * Some CPU exceptions push an error code and some do not. For the ones that
 * do not, we push a fake 0 so the stack looks the same in every case.
 */
.macro STUB num, has_err
isr_\num:
.if \has_err == 0
    push $0
.endif
    push $\num
    jmp isr_common
.data 1
    .long isr_\num
.text
.endm

/* CPU exceptions, vectors 0 to 31 */
STUB 0, 0
STUB 1, 0
STUB 2, 0
STUB 3, 0
STUB 4, 0
STUB 5, 0
STUB 6, 0
STUB 7, 0
STUB 8, 1
STUB 9, 0
STUB 10, 1
STUB 11, 1
STUB 12, 1
STUB 13, 1
STUB 14, 1
STUB 15, 0
STUB 16, 0
STUB 17, 1
STUB 18, 0
STUB 19, 0
STUB 20, 0
STUB 21, 1
STUB 22, 0
STUB 23, 0
STUB 24, 0
STUB 25, 0
STUB 26, 0
STUB 27, 0
STUB 28, 0
STUB 29, 0
STUB 30, 1
STUB 31, 0

/* Hardware interrupts (IRQ 0 to 15), remapped to vectors 32 to 47 */
STUB 32, 0
STUB 33, 0
STUB 34, 0
STUB 35, 0
STUB 36, 0
STUB 37, 0
STUB 38, 0
STUB 39, 0
STUB 40, 0
STUB 41, 0
STUB 42, 0
STUB 43, 0
STUB 44, 0
STUB 45, 0
STUB 46, 0
STUB 47, 0

/* System calls: vector 128 (0x80). Not in the table above, set up separately. */
.global isr_syscall
isr_syscall:
    push $0
    push $128
    jmp isr_common

/*
 * Common path: save all registers, switch to the kernel's data segments, call
 * the C handler with a pointer to the saved state, then restore everything and
 * return from the interrupt.
 *
 * The segment registers are saved and restored because a user program has
 * different ones than the kernel. After iret, the CPU would clear any that
 * don't suit user mode, so we must put the user's own values back.
 */
isr_common:
    pusha
    push %ds
    push %es
    push %fs
    push %gs
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    cld
    push %esp
    call isr_handler
    add $4, %esp
    pop %gs
    pop %fs
    pop %es
    pop %ds
    popa
    add $8, %esp
    iret

.section .note.GNU-stack,"",@progbits
