#include <stdint.h>

#include "kalloc.h"
#include "proc.h"
#include "riscv.h"

#define NTHREAD 4

static struct proc threads[NTHREAD];
static struct context sched_context; /* the scheduler's own saved context */

struct proc *current;

extern void swtch(struct context *old, struct context *new); /* swtch.S */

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

/* Round-robin over the thread table. Each swtch runs a thread until it yields
 * (voluntarily or via a timer-driven yield), then control returns here. */
void scheduler(void)
{
    for (;;) {
        for (int i = 0; i < NTHREAD; i++) {
            struct proc *p = &threads[i];
            if (p->state != RUNNABLE)
                continue;

            p->state = RUNNING;
            current = p;
            swtch(&sched_context, &p->context);
            current = 0; /* thread switched back to the scheduler */
        }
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
