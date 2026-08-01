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

/* sstatus / sie bits */
#define SSTATUS_SIE (1UL << 1) /* S-mode global interrupt enable */
#define SIE_STIE    (1UL << 5) /* S-mode timer interrupt enable */

/* scause: high bit set => interrupt (else synchronous exception) */
#define SCAUSE_INTERRUPT (1UL << 63)
#define IRQ_S_TIMER      5     /* supervisor timer interrupt cause code */

#endif /* RISCV_H */
