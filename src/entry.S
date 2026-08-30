# Boot entry: OpenSBI hands control to the boot hart here at 0x80200000 in
# S-mode, with the hart id in a0. Record it in tp (so cpuid() is a register
# read), set up a stack, then call into C.

.equ HART_STACK_SIZE, 4096 * 4      # 16 KiB per secondary hart

.section .text.entry
.globl _start
_start:
    mv      tp, a0              # tp = hart id (this is the boot hart, id 0)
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

# Secondary-hart entry: SBI hart_start jumps here in S-mode with a0 = hart id,
# paging off. Give this hart its own stack (indexed by hart id), record the id
# in tp, and call into C. .bss is already zeroed by the boot hart.
.globl _hart_start
_hart_start:
    mv      tp, a0              # tp = this hart's id
    la      sp, hart_stacks     # sp = hart_stacks + (id + 1) * HART_STACK_SIZE
    li      t0, HART_STACK_SIZE
    addi    t1, a0, 1
    mul     t1, t1, t0
    add     sp, sp, t1
    call    hart_main           # (a0 = hart id); never returns
3:
    wfi
    j       3b

# 64 KiB boot stack (hart 0) in .bss.
.section .bss.stack, "aw", @nobits
.align 16
.globl stack_bottom
stack_bottom:
    .skip 4096 * 16
.globl stack_top
stack_top:

# Per-hart stacks for the secondary harts (hart id used as the index; hart 0
# uses stack_top above, so its slot here is simply unused).
.align 16
.globl hart_stacks
hart_stacks:
    .skip HART_STACK_SIZE * 4       # NCPU slabs
