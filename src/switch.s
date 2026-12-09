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

.section .note.GNU-stack,"",@progbits
