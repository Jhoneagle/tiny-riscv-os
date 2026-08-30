#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "sbi.h"
#include "spinlock.h"
#include "trap.h"
#include "vm.h"

#define NTHREAD 16 /* enough for init + the user proc + the SMP stress workers */

/* The process table and the single lock that guards every proc's scheduling
 * state (state/chan) and the scheduler's scan of it. A single "big" table lock
 * keeps the SMP scheduling protocol simple and demonstrably correct; per-proc
 * locks would scale better but are far easier to get subtly wrong. */
static struct spinlock ptable_lock;
static struct proc threads[NTHREAD];

struct cpu cpus[NCPU];

extern void swtch(struct context *old, struct context *new); /* swtch.S */

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

/* The first user program, embedded in the kernel image by user/uprog.S and
 * bracketed by these linker-visible symbols. */
extern char user_start[];
extern char user_end[];

int cpuid(void)
{
    return (int)r_tp(); /* tp holds this hart's id, planted at boot */
}

/* Must be called with interrupts disabled (so this hart can't migrate between
 * reading tp and using the result). */
struct cpu *mycpu(void)
{
    return &cpus[cpuid()];
}

struct proc *myproc(void)
{
    push_off();
    struct proc *p = mycpu()->proc;
    pop_off();
    return p;
}

void procinit(void)
{
    initlock(&ptable_lock, "ptable");
}

/* swtch to the scheduler. Must hold ptable_lock and hold no other lock (noff==1);
 * interrupts are off. intena belongs to this hart's push_off chain, but that
 * chain is about to be adopted by the scheduler, so save and restore it around
 * the switch. */
static void sched(void)
{
    struct proc *p = mycpu()->proc;

    if (!holding(&ptable_lock))
        panic("sched: ptable_lock not held");
    if (mycpu()->noff != 1)
        panic("sched: holding another lock");
    if (p->state == RUNNING)
        panic("sched: proc still running");
    if (intr_get())
        panic("sched: interruptible");

    int intena = mycpu()->intena;
    swtch(&p->context, &mycpu()->context);
    mycpu()->intena = intena;
}

/* First thing a freshly scheduled kernel thread runs. The scheduler swtch'd here
 * holding ptable_lock, so release it (which re-enables interrupts, since the
 * scheduler enables them before each acquire). Then run the body; if it returns,
 * retire the thread. */
static void thread_start(void)
{
    release(&ptable_lock);

    struct proc *p = myproc();
    p->fn();

    acquire(&ptable_lock);
    p->state = DEAD;
    sched();          /* to the scheduler; never resumes */
    panic("thread_start: DEAD thread scheduled");
}

/* First-run trampoline for a user process: same ptable_lock hand-off as
 * thread_start, then drop into user mode. */
static void userforkret(void)
{
    release(&ptable_lock);
    usertrapret();
}

struct proc *thread_create(void (*fn)(void), const char *name)
{
    struct proc *p = 0;

    acquire(&ptable_lock);
    for (int i = 0; i < NTHREAD; i++) {
        if (threads[i].state == UNUSED) {
            p = &threads[i];
            p->state = EMBRYO; /* claim the slot so no scheduler runs it yet */
            p->id = i;
            break;
        }
    }
    release(&ptable_lock);
    if (p == 0)
        return 0;

    p->stack = kalloc();
    if (p->stack == 0) {
        acquire(&ptable_lock);
        p->state = UNUSED;
        release(&ptable_lock);
        return 0;
    }

    p->fn = fn;
    p->name = name;
    p->chan = 0;
    p->trapframe = 0;
    for (int i = 0; i < NOFILE; i++)
        p->ofile[i] = 0;
    p->context.ra = (uint64_t)thread_start;
    p->context.sp = (uint64_t)p->stack + PGSIZE; /* stack grows down */

    acquire(&ptable_lock);
    p->state = RUNNABLE;
    release(&ptable_lock);
    return p;
}

/* Create the first user process from the embedded user program. It is a
 * schedulable proc like any kernel thread, except it has a trapframe and, on
 * first schedule, enters userforkret->usertrapret (which drops it into U-mode)
 * rather than a C function body. */
struct proc *userinit(void)
{
    struct proc *p = 0;

    acquire(&ptable_lock);
    for (int i = 0; i < NTHREAD; i++) {
        if (threads[i].state == UNUSED) {
            p = &threads[i];
            p->state = EMBRYO;
            p->id = i;
            break;
        }
    }
    release(&ptable_lock);
    if (p == 0)
        return 0;

    p->stack = kalloc();     /* kernel stack for its trap handling */
    p->trapframe = kalloc(); /* saved user registers */
    void *ustack = kalloc(); /* one page: user stack */
    if (p->stack == 0 || p->trapframe == 0 || ustack == 0) {
        acquire(&ptable_lock);
        p->state = UNUSED;
        release(&ptable_lock);
        return 0;
    }

    for (int i = 0; i < NOFILE; i++)
        p->ofile[i] = 0;

    /* Copy the embedded program into as many pages as it needs and map them
     * user-accessible at USER_TEXT. The program is position-independent (medany
     * PC-relative) and linked at USER_TEXT, so it runs correctly there. */
    uint64_t n = (uint64_t)(user_end - user_start);
    uint64_t npages = (n + PGSIZE - 1) / PGSIZE;
    if (npages == 0)
        npages = 1;
    for (uint64_t pg = 0; pg < npages; pg++) {
        char *code = kalloc();
        if (code == 0) {
            acquire(&ptable_lock);
            p->state = UNUSED;
            release(&ptable_lock);
            return 0;
        }
        for (uint64_t i = 0; i < PGSIZE; i++) {
            uint64_t src = pg * PGSIZE + i;
            code[i] = (src < n) ? user_start[src] : 0;
        }
        mappages(kernel_pagetable, USER_TEXT + pg * PGSIZE, PGSIZE,
                 (uint64_t)code, PTE_R | PTE_W | PTE_X | PTE_U);
    }

    mappages(kernel_pagetable, USER_STACK, PGSIZE, (uint64_t)ustack,
             PTE_R | PTE_W | PTE_U);

    p->trapframe->epc = USER_TEXT;          /* first user instruction */
    p->trapframe->sp = USER_STACK + PGSIZE; /* user stack grows down */

    p->fn = 0;
    p->name = "fstest";
    p->chan = 0;
    p->context.ra = (uint64_t)userforkret; /* scheduler drops it into user here */
    p->context.sp = (uint64_t)p->stack + PGSIZE;

    acquire(&ptable_lock);
    p->state = RUNNABLE;
    release(&ptable_lock);
    return p;
}

/* Per-hart scheduler. Each hart runs this loop, pulling RUNNABLE procs off the
 * shared table and switching into them. ptable_lock is held across the switch
 * and released by the proc side (in sched/thread_start) — so the lock protects
 * the state transition on both sides of the swtch. Never returns. */
void scheduler(void)
{
    struct cpu *c = mycpu();
    c->proc = 0;

    for (;;) {
        /* Enable interrupts before acquiring: a device IRQ or IPI can then wake
         * a sleeper, and intena is captured as "on" for the release below. */
        intr_on();

        acquire(&ptable_lock);
        int ran = 0;
        for (int i = 0; i < NTHREAD; i++) {
            struct proc *p = &threads[i];
            if (p->state != RUNNABLE)
                continue;

            ran = 1;
            p->state = RUNNING;
            c->proc = p;
            swtch(&c->context, &p->context);
            c->proc = 0; /* proc switched back to the scheduler */
        }
        release(&ptable_lock);

        if (!ran) {
            /* Nothing runnable: idle with interrupts on so a timer tick or an
             * IPI from another hart's wakeup() can rouse us. */
            intr_on();
            __asm__ volatile("wfi");
        }
    }
}

/* Block on `chan`, releasing `lk` while asleep. Acquiring ptable_lock before
 * releasing lk closes the lost-wakeup window: a concurrent wakeup() must hold
 * ptable_lock, so it cannot run between us setting SLEEPING and switching away. */
void sleep(void *chan, struct spinlock *lk)
{
    struct proc *p = myproc();
    if (p == 0)
        panic("sleep: not in a proc");

    if (lk != &ptable_lock) {
        acquire(&ptable_lock);
        release(lk);
    }

    p->chan = chan;
    p->state = SLEEPING;
    sched();
    p->chan = 0; /* re-scheduled: wakeup ran and set us RUNNABLE */

    if (lk != &ptable_lock) {
        release(&ptable_lock);
        acquire(lk);
    }
}

/* Mark every proc sleeping on `chan` runnable, then kick the other harts so an
 * idle one picks the woken proc up promptly rather than waiting for its next
 * timer tick. */
void wakeup(void *chan)
{
    acquire(&ptable_lock);
    for (int i = 0; i < NTHREAD; i++) {
        struct proc *p = &threads[i];
        if (p->state == SLEEPING && p->chan == chan)
            p->state = RUNNABLE;
    }
    release(&ptable_lock);

    /* IPI the other harts (a supervisor software interrupt) to break them out of
     * wfi. Harmless if they are busy — the handler just clears the pending bit. */
    unsigned long mask = 0;
    push_off();
    int self = cpuid();
    for (int i = 0; i < NCPU; i++)
        if (i != self)
            mask |= 1UL << i;
    pop_off();
    if (mask)
        sbi_send_ipi(mask, 0);
}

void yield(void)
{
    struct proc *p = myproc();
    if (p == 0)
        return;

    acquire(&ptable_lock);
    if (p->state == RUNNING)
        p->state = RUNNABLE;
    sched();
    release(&ptable_lock);
}
