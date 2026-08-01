#include <stdint.h>

#include "printf.h"
#include "riscv.h"
#include "sbi.h"
#include "trap.h"

extern void kernelvec(void); /* defined in trap.S */

/* QEMU virt's timer runs at 10 MHz (aclint-mtimer, per the OpenSBI boot log). */
#define TIMEBASE_HZ    10000000UL
#define TICKS_PER_SEC  2UL
#define TIMER_INTERVAL (TIMEBASE_HZ / TICKS_PER_SEC)

static uint64_t next_tick; /* absolute time of the next timer interrupt */
static uint64_t ticks;     /* number of timer interrupts handled */

void trap_init(void)
{
    w_stvec((uint64_t)kernelvec); /* direct mode; vector is 4-byte aligned */
}

void timer_init(void)
{
    next_tick = r_time() + TIMER_INTERVAL;
    sbi_set_timer(next_tick);
    w_sie(r_sie() | SIE_STIE);            /* enable S-mode timer interrupt */
    w_sstatus(r_sstatus() | SSTATUS_SIE); /* enable S-mode interrupts */
}

static void timer_tick(void)
{
    ticks++;
    kprintf("tick %lu\n", ticks);
    next_tick += TIMER_INTERVAL;
    sbi_set_timer(next_tick); /* re-arm for the next tick */
}

static void hang(void)
{
    for (;;)
        __asm__ volatile("wfi");
}

void trap_handler(void)
{
    uint64_t cause = r_scause();

    if (cause & SCAUSE_INTERRUPT) {
        if ((cause & 0xff) == IRQ_S_TIMER) {
            timer_tick();
            return;
        }
        kprintf("\n*** unexpected interrupt: scause=%lx ***\n", cause);
        hang();
    }

    /* Synchronous exception: decode it rather than silently re-looping. */
    kprintf("\n*** exception: scause=%lx sepc=%lx stval=%lx ***\n",
            cause, r_sepc(), r_stval());
    hang();
}
