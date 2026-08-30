#ifndef RISCV_H
#define RISCV_H

#include <stdint.h>

/* --- S-mode CSR accessors --- */

static inline uint64_t r_sstatus(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, sstatus" : "=r"(x));
    return x;
}

static inline void w_sstatus(uint64_t x)
{
    __asm__ volatile("csrw sstatus, %0" : : "r"(x));
}

static inline uint64_t r_sie(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, sie" : "=r"(x));
    return x;
}

static inline void w_sie(uint64_t x)
{
    __asm__ volatile("csrw sie, %0" : : "r"(x));
}

static inline void w_stvec(uint64_t x)
{
    __asm__ volatile("csrw stvec, %0" : : "r"(x));
}

static inline uint64_t r_scause(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, scause" : "=r"(x));
    return x;
}

static inline uint64_t r_sepc(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, sepc" : "=r"(x));
    return x;
}

static inline void w_sepc(uint64_t x)
{
    __asm__ volatile("csrw sepc, %0" : : "r"(x));
}

static inline uint64_t r_stval(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, stval" : "=r"(x));
    return x;
}

/* Read the time CSR (mtime shadow; readable in S-mode via scounteren.TM). */
static inline uint64_t r_time(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, time" : "=r"(x));
    return x;
}

/* Thread pointer (tp): we stash the hart id here at boot so cpuid() is a cheap
 * register read. */
static inline uint64_t r_tp(void)
{
    uint64_t x;
    __asm__ volatile("mv %0, tp" : "=r"(x));
    return x;
}

static inline void w_tp(uint64_t x)
{
    __asm__ volatile("mv tp, %0" : : "r"(x));
}

/* S-mode interrupt-pending register (holds SSIP for software interrupts/IPIs). */
static inline uint64_t r_sip(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, sip" : "=r"(x));
    return x;
}

static inline void w_sip(uint64_t x)
{
    __asm__ volatile("csrw sip, %0" : : "r"(x));
}

static inline uint64_t r_satp(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, satp" : "=r"(x));
    return x;
}

static inline void w_satp(uint64_t x)
{
    __asm__ volatile("csrw satp, %0" : : "r"(x));
}

/* Flush the whole TLB. */
static inline void sfence_vma(void)
{
    __asm__ volatile("sfence.vma zero, zero");
}

/* S-mode interrupt enable state (sstatus.SIE). */
static inline int intr_get(void)
{
    uint64_t x;
    __asm__ volatile("csrr %0, sstatus" : "=r"(x));
    return (x & (1UL << 1)) != 0;
}

static inline void intr_on(void)
{
    __asm__ volatile("csrs sstatus, %0" : : "r"(1UL << 1));
}

static inline void intr_off(void)
{
    __asm__ volatile("csrc sstatus, %0" : : "r"(1UL << 1));
}

/* sstatus / sie bits */
#define SSTATUS_SIE  (1UL << 1) /* S-mode global interrupt enable */
#define SSTATUS_SPIE (1UL << 5) /* interrupt-enable state before the trap */
#define SSTATUS_SPP  (1UL << 8) /* previous privilege: 1=S, 0=U */
#define SIE_SSIE     (1UL << 1) /* S-mode software interrupt enable (IPIs) */
#define SIE_STIE     (1UL << 5) /* S-mode timer interrupt enable */
#define SIE_SEIE     (1UL << 9) /* S-mode external interrupt enable */

#define SIP_SSIP     (1UL << 1) /* S-mode software interrupt pending (an IPI) */

/* scause: high bit set => interrupt (else synchronous exception) */
#define SCAUSE_INTERRUPT (1UL << 63)
#define IRQ_S_SOFT       1     /* supervisor software interrupt cause code (IPI) */
#define IRQ_S_TIMER      5     /* supervisor timer interrupt cause code */
#define IRQ_S_EXT        9     /* supervisor external interrupt cause code */
#define SCAUSE_ECALL_U   8     /* environment call from U-mode (syscall) */

/* --- Sv39 paging --- */

#define PGSIZE  4096
#define PGSHIFT 12
#define PGROUNDUP(a)   (((a) + PGSIZE - 1) & ~((uint64_t)PGSIZE - 1))
#define PGROUNDDOWN(a) ((a) & ~((uint64_t)PGSIZE - 1))

/* Page-table entry permission / status bits */
#define PTE_V (1UL << 0) /* valid */
#define PTE_R (1UL << 1) /* readable */
#define PTE_W (1UL << 2) /* writable */
#define PTE_X (1UL << 3) /* executable */
#define PTE_U (1UL << 4) /* user-accessible */
#define PTE_G (1UL << 5) /* global */
#define PTE_A (1UL << 6) /* accessed */
#define PTE_D (1UL << 7) /* dirty */

/* Physical address <-> PTE (PPN sits in bits 53:10). */
#define PA2PTE(pa)     ((((uint64_t)(pa)) >> 12) << 10)
#define PTE2PA(pte)    ((((uint64_t)(pte)) >> 10) << 12)
#define PTE_FLAGS(pte) ((uint64_t)(pte) & 0x3FF)

/* Extract the 9-bit page-table index for a level (0..2) from a VA. */
#define PXMASK         0x1FFUL
#define PXSHIFT(level) (PGSHIFT + (9 * (level)))
#define PX(level, va)  ((((uint64_t)(va)) >> PXSHIFT(level)) & PXMASK)

/* satp: mode = Sv39 (8) in the top nibble, root table PPN in the low bits. */
#define SATP_SV39     (8UL << 60)
#define MAKE_SATP(pt) (SATP_SV39 | (((uint64_t)(pt)) >> 12))

/* Highest Sv39 virtual address (one bit below the sign-extension boundary). */
#define MAXVA (1UL << (9 + 9 + 9 + 12 - 1))

#endif /* RISCV_H */
