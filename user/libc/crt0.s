/*
 * Program startup. The kernel jumps here with the stack looking like this:
 *
 *     (%esp)    argc
 *     4(%esp)   argv[0]
 *     8(%esp)   argv[1] ...
 *               NULL
 *
 * We call main(argc, argv), and when main returns we call exit with its result,
 * so a program can just "return 0" from main.
 */
.section .text.start, "ax", @progbits

.global _start
_start:
    xor %ebp, %ebp
    mov (%esp), %eax        /* argc */
    lea 4(%esp), %edx       /* argv */
    push %edx
    push %eax
    call main
    add $8, %esp
    push %eax
    call exit
1:  jmp 1b                  /* not reached */

.section .note.GNU-stack,"",@progbits
