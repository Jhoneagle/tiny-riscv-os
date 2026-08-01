#include <stdint.h>

#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "sbi.h"
#include "trap.h"

extern void kernelvec(void); /* defined in trap.S */

/* QEMU virt's timer runs at 10 MHz (aclint-mtimer, per the OpenSBI boot log).
 * A 100 Hz tick gives ~10 ms scheduler time slices. */
#define TIMEBASE_HZ    10000000UL
#define TICKS_PER_SEC  100UL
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
    w_sie(r_sie() | SIE_STIE); /* enable the timer source in sie */

    /* Note: the global sstatus.SIE is deliberately NOT set here. The scheduler
     * must run with interrupts off; each thread enables them itself (via
     * thread_start on first run, and via sret when resumed). Enabling them
     * globally would let a timer fire inside the scheduler's own switch window
     * and corrupt a thread's saved context. */
}

static void timer_tick(void)
{
    ticks++;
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
            if (current != 0) /* preempt the running thread */
                yield();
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
