# Boot entry: OpenSBI hands control here at 0x80200000 in S-mode.
# Set up a stack, then call into C. That's all M0 needs.

.section .text.entry
.globl _start
_start:
    la      sp, stack_top       # give C code a stack

    # Zero .bss so C sees zero-initialized statics (and a clean stack region).
    la      t0, __bss_start
    la      t1, __bss_end
1:
    bgeu    t0, t1, 2f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       1b
2:
    call    kernel_main         # never returns
halt:
    wfi
    j       halt

# 64 KiB boot stack in .bss.
.section .bss.stack, "aw", @nobits
.align 16
.globl stack_bottom
stack_bottom:
    .skip 4096 * 16
.globl stack_top
stack_top:
