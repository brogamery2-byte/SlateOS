/* Linker script for user programs: one flat piece of memory starting at the user base address. */
ENTRY(_start)

SECTIONS
{
    . = 0x40000000;

    .text : {
        *(.text.start)
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    .data : {
        *(.data .data.*)
    }

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
        *(.note*)
    }
}
