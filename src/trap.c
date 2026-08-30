#include <stdint.h>

#include "plic.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "sbi.h"
#include "syscall.h"
#include "trap.h"
#include "virtio_disk.h"

extern void kernelvec(void);          /* defined in trap.S */
extern void uservec(void);            /* defined in trap.S */
extern void userret(uint64_t tf);     /* defined in trap.S */

/* QEMU virt's timer runs at 10 MHz (aclint-mtimer, per the OpenSBI boot log).
 * A 100 Hz tick gives ~10 ms scheduler time slices. */
#define TIMEBASE_HZ    10000000UL
#define TICKS_PER_SEC  100UL
#define TIMER_INTERVAL (TIMEBASE_HZ / TICKS_PER_SEC)

static uint64_t next_tick[NCPU]; /* per-hart absolute time of the next tick */
static uint64_t ticks;           /* total timer interrupts across all harts */

void trap_init(void)
{
    w_stvec((uint64_t)kernelvec); /* direct mode; vector is 4-byte aligned */
}

void timer_init(void)
{
    int id = cpuid();
    next_tick[id] = r_time() + TIMER_INTERVAL;
    sbi_set_timer(next_tick[id]);
    w_sie(r_sie() | SIE_STIE | SIE_SSIE); /* timer + software (IPI) sources */

    /* Note: the global sstatus.SIE is deliberately NOT set here. The scheduler
     * must run with interrupts off; each thread enables them itself (via
     * thread_start on first run, and via sret when resumed). Enabling them
     * globally would let a timer fire inside the scheduler's own switch window
     * and corrupt a thread's saved context. */
}

static void timer_tick(void)
{
    __sync_fetch_and_add(&ticks, 1); /* shared across harts: bump atomically */
    int id = cpuid();
    next_tick[id] += TIMER_INTERVAL;
    sbi_set_timer(next_tick[id]); /* re-arm this hart's next tick */
}

/* A supervisor software interrupt: another hart sent us an IPI (from wakeup) to
 * break us out of wfi so the scheduler re-scans. Clear the pending bit so it
 * does not immediately refire. */
static void soft_intr(void)
{
    w_sip(r_sip() & ~SIP_SSIP);
}

static void hang(void)
{
    for (;;)
        __asm__ volatile("wfi");
}

/* A supervisor external interrupt: ask the PLIC which device fired, dispatch it,
 * and tell the PLIC we are done. Shared by the kernel and user trap paths. */
static void devintr_ext(void)
{
    int irq = plic_claim();

    if (irq >= 1 && irq <= 8) /* one of the virtio-mmio slots (the disk) */
        virtio_disk_intr();
    else if (irq != 0)
        kprintf("\n*** unexpected external irq %d ***\n", irq);

    if (irq != 0)
        plic_complete(irq);
}

void trap_handler(void)
{
    uint64_t cause = r_scause();

    if (cause & SCAUSE_INTERRUPT) {
        if ((cause & 0xff) == IRQ_S_EXT) {
            devintr_ext();
            return;
        }
        if ((cause & 0xff) == IRQ_S_SOFT) {
            soft_intr();
            return;
        }
        if ((cause & 0xff) == IRQ_S_TIMER) {
            timer_tick();
            if (myproc() != 0) /* preempt the running thread */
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

/* Return to user mode: arm the user trap vector, set the return privilege and
 * pc, and restore user registers via userret. Also the entry point a fresh
 * user process is first scheduled into (its context.ra points here). */
void usertrapret(void)
{
    /* From here until sret we must not take a kernel trap: stvec now points at
     * uservec, which assumes it is entered from user with sscratch set up. */
    intr_off();
    w_stvec((uint64_t)uservec);

    struct proc *p = myproc();
    struct trapframe *tf = p->trapframe;
    tf->kernel_sp = (uint64_t)p->stack + PGSIZE; /* stack for the next trap */
    tf->kernel_hartid = (uint64_t)cpuid();       /* uservec reloads tp from this */

    uint64_t x = r_sstatus();
    x &= ~SSTATUS_SPP; /* SPP=0: sret returns to U-mode */
    x |= SSTATUS_SPIE; /* SPIE=1: interrupts on once back in user */
    w_sstatus(x);

    w_sepc(tf->epc);
    userret((uint64_t)tf); /* never returns */
}

/* C half of the user trap path, called from uservec on the kernel stack. */
void usertrap(void)
{
    w_stvec((uint64_t)kernelvec); /* nested traps from here are kernel traps */

    struct proc *p = myproc();
    uint64_t cause = r_scause();

    if (cause & SCAUSE_INTERRUPT) {
        if ((cause & 0xff) == IRQ_S_EXT) {
            devintr_ext();
        } else if ((cause & 0xff) == IRQ_S_SOFT) {
            soft_intr();
        } else if ((cause & 0xff) == IRQ_S_TIMER) {
            timer_tick();
            yield(); /* preempt the user process, same as a kernel thread */
        } else {
            kprintf("\n*** user: unexpected interrupt scause=%lx ***\n", cause);
            p->state = DEAD;
        }
    } else if ((cause & 0xff) == SCAUSE_ECALL_U) {
        p->trapframe->epc += 4; /* resume past the ecall, not on it */
        syscall();
    } else {
        kprintf("\n*** user exception: scause=%lx sepc=%lx stval=%lx"
                " -- killing process ***\n",
                cause, r_sepc(), r_stval());
        p->state = DEAD;
    }

    if (p->state == DEAD)
        yield(); /* to the scheduler; a dead proc is never rescheduled */
    usertrapret();
}
