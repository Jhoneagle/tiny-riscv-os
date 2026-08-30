#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "proc.h"
#include "riscv.h"
#include "trap.h"
#include "vm.h"

#define NTHREAD 4

static struct proc threads[NTHREAD];
static struct context sched_context; /* the scheduler's own saved context */

struct proc *current;

extern void swtch(struct context *old, struct context *new); /* swtch.S */

/* The first user program, embedded in the kernel image by user/initcode.S and
 * bracketed by these linker-visible symbols. */
extern char user_start[];
extern char user_end[];

/* First thing a freshly scheduled thread runs. Enable interrupts (so the timer
 * can preempt it) and call its body; if the body ever returns, retire. */
static void thread_start(void)
{
    intr_on();
    current->fn();

    current->state = DEAD;
    yield();
    for (;;)
        ;
}

struct proc *thread_create(void (*fn)(void), const char *name)
{
    for (int i = 0; i < NTHREAD; i++) {
        struct proc *p = &threads[i];
        if (p->state != UNUSED)
            continue;

        p->stack = kalloc();
        if (p->stack == 0)
            return 0;

        p->fn = fn;
        p->name = name;
        p->id = i;
        p->context.ra = (uint64_t)thread_start;
        p->context.sp = (uint64_t)p->stack + PGSIZE; /* stack grows down */
        p->state = RUNNABLE;
        return p;
    }
    return 0;
}

/* Create the first user process from the embedded user program. It is a
 * schedulable proc like any kernel thread, except it has a trapframe and, on
 * first schedule, enters usertrapret (which drops it into U-mode) rather than a
 * C function body. */
struct proc *userinit(void)
{
    struct proc *p = 0;
    for (int i = 0; i < NTHREAD; i++) {
        if (threads[i].state == UNUSED) {
            p = &threads[i];
            p->id = i;
            break;
        }
    }
    if (p == 0)
        return 0;

    p->stack = kalloc();     /* kernel stack for its trap handling */
    p->trapframe = kalloc(); /* saved user registers */
    void *ustack = kalloc(); /* one page: user stack */
    if (p->stack == 0 || p->trapframe == 0 || ustack == 0)
        return 0; /* out of memory: leave the slot UNUSED */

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
        if (code == 0)
            return 0;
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
    p->context.ra = (uint64_t)usertrapret; /* scheduler drops it into user here */
    p->context.sp = (uint64_t)p->stack + PGSIZE;
    p->state = RUNNABLE;
    return p;
}

/* Round-robin over the thread table. Each swtch runs a proc until it yields
 * (voluntarily or via a timer-driven yield), then control returns here. When
 * nothing is runnable, idle with interrupts enabled so a device interrupt can
 * wake a sleeping proc. Never returns. */
void scheduler(void)
{
    for (;;) {
        int ran = 0;
        for (int i = 0; i < NTHREAD; i++) {
            struct proc *p = &threads[i];
            if (p->state != RUNNABLE)
                continue;

            ran = 1;
            p->state = RUNNING;
            current = p;
            swtch(&sched_context, &p->context);
            current = 0; /* proc switched back to the scheduler */
        }
        if (!ran) {
            /* Idle. The scheduler otherwise runs with interrupts off; enable
             * them here so a disk/timer interrupt can arrive and mark a
             * sleeping proc runnable, then disable again before the next pass. */
            intr_on();
            __asm__ volatile("wfi");
            intr_off();
        }
    }
}

/* Block on `chan`. Called with interrupts off; the swtch to the scheduler keeps
 * them off, so no wakeup can slip in between marking us SLEEPING and switching
 * away. Returns (interrupts still off) once someone wakeup()s this channel. */
void sleep(void *chan)
{
    struct proc *p = current;
    if (p == 0)
        return; /* nothing to block outside a proc context */

    p->chan = chan;
    p->state = SLEEPING;
    swtch(&p->context, &sched_context);
    p->chan = 0; /* re-scheduled: wakeup ran and set us RUNNABLE */
}

/* Mark every proc sleeping on `chan` runnable. Called from interrupt context. */
void wakeup(void *chan)
{
    for (int i = 0; i < NTHREAD; i++) {
        struct proc *p = &threads[i];
        if (p->state == SLEEPING && p->chan == chan)
            p->state = RUNNABLE;
    }
}

void yield(void)
{
    struct proc *p = current;
    if (p == 0)
        return;

    /* The switch must be atomic w.r.t. interrupts; remember whether they were
     * on so a cooperative caller gets them back (a timer-driven caller returns
     * through sret, which restores the enable bit itself). */
    int was_on = intr_get();
    intr_off();

    if (p->state == RUNNING)
        p->state = RUNNABLE;
    swtch(&p->context, &sched_context);

    if (was_on)
        intr_on();
}
