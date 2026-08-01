OUTPUT_ARCH("riscv")
ENTRY(_start)

/*
 * With `-bios default` QEMU runs OpenSBI at 0x80000000 and jumps to the
 * loaded kernel at 0x80200000 in S-mode. Link there.
 */
BASE_ADDR = 0x80200000;

SECTIONS
{
    . = BASE_ADDR;

    .text : {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    /* Page-align the text/rodata boundary so paging can map it R+X while the
     * rest of RAM is mapped R+W. */
    . = ALIGN(4096);
    etext = .;

    .data : {
        *(.data .data.*)
    }

    .bss : {
        . = ALIGN(8);
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        . = ALIGN(8);
        __bss_end = .;
    }

    . = ALIGN(16);
    __kernel_end = .;
}
