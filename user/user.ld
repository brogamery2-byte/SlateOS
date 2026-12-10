/*
 * Linker script for user programs. The result is an ELF executable whose
 * single loadable segment starts at the user base address. The kernel's ELF
 * loader reads that segment's address and size from the file.
 */
ENTRY(_start)

PHDRS
{
    image PT_LOAD FLAGS(7);   /* readable, writable and executable */
}

SECTIONS
{
    . = 0x40000000;

    .text : {
        *(.text.start)
        *(.text .text.*)
    } :image

    .rodata : {
        *(.rodata .rodata.*)
    } :image

    .data : {
        *(.data .data.*)
    } :image

    /* Takes no space in the file. The loader provides it as zeroed memory. */
    .bss : {
        *(.bss .bss.*)
        *(COMMON)
    } :image

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note*)
    }
}
