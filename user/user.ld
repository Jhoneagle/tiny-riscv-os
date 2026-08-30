/* Link a user program at USER_TEXT (0x1000, matching src/memlayout.h). The
 * kernel copies the flat binary to this address and enters _start. Keep _start
 * (.text.start) first so the entry is at offset 0. */
OUTPUT_ARCH("riscv")
ENTRY(_start)

SECTIONS
{
    . = 0x1000;

    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    }
    .rodata : {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    }
    .data : {
        *(.data .data.*)
        *(.sdata .sdata.*)
    }
    .bss : {
        *(.bss .bss.*)
        *(.sbss .sbss.*)
    }
}
