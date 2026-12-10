/*
 * The initial ramdisk: a tar archive built by the Makefile (see initrd/ and
 * the user programs), embedded in the kernel image as it is.
 */
.section .rodata
.balign 4

.global initrd_start
.global initrd_end
initrd_start:
.incbin "build/initrd.tar"
initrd_end:

.section .note.GNU-stack,"",@progbits
