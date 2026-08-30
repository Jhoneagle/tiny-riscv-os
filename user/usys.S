#include "syscall.h"

# Entry point for a user program: call main, then exit with its return value.
# Kept first in the image by the linker script (.text.start at USER_TEXT).
.section .text.start
.globl _start
_start:
    call    main
    li      a7, SYS_exit    # main's return value is already in a0
    ecall
1:
    j       1b

# Syscall stubs. The kernel preserves every user register except a0 (the return
# value) across the trap, so each stub just loads the number and ecalls.
.section .text

.globl open
open:
    li      a7, SYS_open
    ecall
    ret

.globl read
read:
    li      a7, SYS_read
    ecall
    ret

.globl write
write:
    li      a7, SYS_write
    ecall
    ret

.globl close
close:
    li      a7, SYS_close
    ecall
    ret

.globl exit
exit:
    li      a7, SYS_exit
    ecall
    ret
