#ifndef SPINLOCK_H
#define SPINLOCK_H

#include <stdint.h>

struct cpu; /* defined in proc.h */

/* A mutual-exclusion spinlock. Busy-waits on an atomic test-and-set, so it must
 * only ever be held for short, non-sleeping critical sections. Acquiring one
 * also disables interrupts on this hart (via push_off) so a trap handler can't
 * deadlock against a lock the interrupted code already holds. */
struct spinlock {
    volatile uint32_t locked; /* 1 = held */
    const char *name;         /* for debugging / panics */
    struct cpu *cpu;          /* the hart holding it, or 0 */
};

void initlock(struct spinlock *lk, const char *name);
void acquire(struct spinlock *lk);
void release(struct spinlock *lk);
int holding(struct spinlock *lk); /* does this hart hold lk? */

/* Nestable interrupt disable. push_off saves the pre-disable interrupt state on
 * the first level and restores it when the last level is popped. */
void push_off(void);
void pop_off(void);

#endif /* SPINLOCK_H */
