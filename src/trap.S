# S-mode trap vector (M1). Traps taken in the kernel land here via stvec
# (direct mode). Save caller-saved registers, call the C handler, restore,
# and sret. Interrupts arrive asynchronously, so every caller-saved register
# must be preserved.

.section .text
.balign 4                       # stvec needs 4-byte alignment (mode bits = 0)
.globl kernelvec
kernelvec:
    addi    sp, sp, -144
    sd      ra, 0(sp)
    sd      t0, 8(sp)
    sd      t1, 16(sp)
    sd      t2, 24(sp)
    sd      t3, 32(sp)
    sd      t4, 40(sp)
    sd      t5, 48(sp)
    sd      t6, 56(sp)
    sd      a0, 64(sp)
    sd      a1, 72(sp)
    sd      a2, 80(sp)
    sd      a3, 88(sp)
    sd      a4, 96(sp)
    sd      a5, 104(sp)
    sd      a6, 112(sp)
    sd      a7, 120(sp)
    csrr    t0, sepc
    csrr    t1, sstatus
    sd      t0, 128(sp)
    sd      t1, 136(sp)

    call    trap_handler

    ld      t0, 128(sp)
    ld      t1, 136(sp)
    csrw    sepc, t0
    csrw    sstatus, t1
    ld      ra, 0(sp)
    ld      t0, 8(sp)
    ld      t1, 16(sp)
    ld      t2, 24(sp)
    ld      t3, 32(sp)
    ld      t4, 40(sp)
    ld      t5, 48(sp)
    ld      t6, 56(sp)
    ld      a0, 64(sp)
    ld      a1, 72(sp)
    ld      a2, 80(sp)
    ld      a3, 88(sp)
    ld      a4, 96(sp)
    ld      a5, 104(sp)
    ld      a6, 112(sp)
    ld      a7, 120(sp)
    addi    sp, sp, 144

    sret

# ---------------------------------------------------------------------------
# User trap path (M4). Because the kernel is mapped (non-U) into the same page
# table the user runs on, there is no trampoline and no satp switch here: the
# CPU can execute uservec and reach the trapframe directly on a U->S trap.
#
# On entry sscratch holds the current process's trapframe pointer (planted by
# userret). Field offsets below MUST match struct trapframe in proc.h.
# ---------------------------------------------------------------------------
.balign 4
.globl uservec
uservec:
    csrrw   a0, sscratch, a0        # a0 = trapframe ptr; sscratch = user a0

    sd      ra, 16(a0)
    sd      sp, 24(a0)
    sd      gp, 32(a0)
    sd      tp, 40(a0)
    sd      t0, 48(a0)
    sd      t1, 56(a0)
    sd      t2, 64(a0)
    sd      s0, 72(a0)
    sd      s1, 80(a0)
    sd      a1, 96(a0)
    sd      a2, 104(a0)
    sd      a3, 112(a0)
    sd      a4, 120(a0)
    sd      a5, 128(a0)
    sd      a6, 136(a0)
    sd      a7, 144(a0)
    sd      s2, 152(a0)
    sd      s3, 160(a0)
    sd      s4, 168(a0)
    sd      s5, 176(a0)
    sd      s6, 184(a0)
    sd      s7, 192(a0)
    sd      s8, 200(a0)
    sd      s9, 208(a0)
    sd      s10, 216(a0)
    sd      s11, 224(a0)
    sd      t3, 232(a0)
    sd      t4, 240(a0)
    sd      t5, 248(a0)
    sd      t6, 256(a0)

    csrr    t0, sscratch            # the user's a0 we displaced above
    sd      t0, 88(a0)
    csrr    t0, sepc                # user pc
    sd      t0, 8(a0)

    ld      sp, 0(a0)               # switch to the kernel stack
    ld      tp, 264(a0)             # restore this hart's id (user may have clobbered tp)
    call    usertrap                # C handler; returns to user via userret
1:
    j       1b                      # usertrap never returns here

# void userret(uint64_t trapframe)
# Restore user registers from the trapframe and drop back to U-mode. sepc and
# sstatus (SPP=0, SPIE=1) are set by usertrapret before this is called.
.globl userret
userret:
    csrw    sscratch, a0            # so the next uservec finds the trapframe

    ld      ra, 16(a0)
    ld      sp, 24(a0)
    ld      gp, 32(a0)
    ld      tp, 40(a0)
    ld      t0, 48(a0)
    ld      t1, 56(a0)
    ld      t2, 64(a0)
    ld      s0, 72(a0)
    ld      s1, 80(a0)
    ld      a1, 96(a0)
    ld      a2, 104(a0)
    ld      a3, 112(a0)
    ld      a4, 120(a0)
    ld      a5, 128(a0)
    ld      a6, 136(a0)
    ld      a7, 144(a0)
    ld      s2, 152(a0)
    ld      s3, 160(a0)
    ld      s4, 168(a0)
    ld      s5, 176(a0)
    ld      s6, 184(a0)
    ld      s7, 192(a0)
    ld      s8, 200(a0)
    ld      s9, 208(a0)
    ld      s10, 216(a0)
    ld      s11, 224(a0)
    ld      t3, 232(a0)
    ld      t4, 240(a0)
    ld      t5, 248(a0)
    ld      t6, 256(a0)
    ld      a0, 88(a0)              # restore user a0 last (was our base ptr)

    sret
