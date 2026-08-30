#include "syscall.h"

# The first user program (M4). It runs in U-mode at USER_TEXT, entered by
# usertrapret. It:
#   1. writes a greeting via sys_write,
#   2. deliberately calls sys_write with an unmapped pointer to show the kernel
#      rejects it (returns -1) instead of faulting,
#   3. exits via sys_exit (which powers the machine off).
#
# The code is position-independent (compiled -mcmodel=medany, so `la` is
# PC-relative), and its message lives in the same page, so the whole blob runs
# correctly after being copied to USER_TEXT. It is bracketed by user_start /
# user_end for the loader in proc.c.

.section .text.user,"ax",@progbits
.globl user_start
user_start:
    li      a0, 1                   # fd = stdout
    la      a1, message             # buf (PC-relative)
    li      a2, msgend - message    # len
    li      a7, SYS_write
    ecall

    li      a0, 1                   # fd = stdout
    li      a1, 0x40000000          # unmapped VA: must be rejected
    li      a2, 8
    li      a7, SYS_write
    ecall

    li      a0, 0                   # exit code
    li      a7, SYS_exit
    ecall

1:
    j       1b                      # not reached (exit powers off)

message:
    .ascii  "hello from U-mode via sys_write!\n"
msgend:

.globl user_end
user_end:
