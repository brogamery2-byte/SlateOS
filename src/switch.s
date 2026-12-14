/* SlateOS context switch: swap from one task's stack to another's. */

.section .text

/*
 * void switch_context(uint32_t *old_esp, uint32_t new_esp)
 *
 * Saves the registers the C compiler expects us to preserve (ebp, ebx, esi,
 * edi) on the old stack, stores the old stack pointer, switches to the new
 * stack, restores the same registers from it and returns. The return lands
 * wherever the new task was last suspended, or in task_trampoline for a task
 * that has never run.
 */
.global switch_context
switch_context:
    mov 4(%esp), %eax      /* old_esp: where to store the old stack pointer */
    mov 8(%esp), %edx      /* new_esp: the stack to switch to */
    push %ebp
    push %ebx
    push %esi
    push %edi
    mov %esp, (%eax)
    mov %edx, %esp
    pop %edi
    pop %esi
    pop %ebx
    pop %ebp
    ret

/*
 * First code a new task runs. task_create put the entry function in ebx and
 * its argument in esi. Interrupts are still off here (we arrive from the
 * scheduler), so turn them on.
 */
.global task_trampoline
task_trampoline:
    sti
    push %esi
    call *%ebx
    add $4, %esp
    call task_exit         /* the function returned: the task is finished */
1:  hlt
    jmp 1b

/*
 * void enter_user_mode(uint32_t entry, uint32_t user_stack)
 *
 * The CPU only lowers its privilege level through iret. So we build the stack
 * frame an interrupt would have left (ss, esp, eflags, cs, eip) with user
 * values and execute iret. It "returns" into ring 3 at the program's entry.
 */
.global enter_user_mode
enter_user_mode:
    mov 4(%esp), %ecx      /* entry point */
    mov 8(%esp), %edx      /* user stack pointer */
    mov $0x23, %ax         /* user data selector */
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    push $0x23             /* ss */
    push %edx              /* esp */
    push $0x202            /* eflags: interrupts on */
    push $0x1B             /* cs: user code selector */
    push %ecx              /* eip */
    iret

/*
 * void fork_return(const struct regs *r)
 *
 * Used by the child of a fork. r holds the registers the parent had when it
 * called fork (see regs.h for the layout; the numbers below are the offsets of
 * its fields). We load them, except that eax, the result of the system call,
 * is 0 in the child, and return to user mode with iret.
 */
.global fork_return
fork_return:
    cli
    mov 4(%esp), %esi
    push 72(%esi)          /* ss */
    push 68(%esi)          /* user esp */
    push 64(%esi)          /* eflags */
    push 60(%esi)          /* cs */
    push 56(%esi)          /* eip */
    mov 16(%esi), %edi
    mov 24(%esi), %ebp
    mov 32(%esi), %ebx
    mov 36(%esi), %edx
    mov 40(%esi), %ecx
    mov 20(%esi), %esi     /* last: esi was our pointer to the saved registers */
    mov $0x23, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    xor %eax, %eax         /* fork returns 0 in the child */
    iret

.section .note.GNU-stack,"",@progbits
