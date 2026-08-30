/* SMP spinlocks (after xv6's spinlock.c). Built on the C11/GCC atomic builtins,
 * which lower to RISC-V's amoswap.w (acquire) and an atomic store (release).
 *
 * acquire()/release() bracket every short critical section that guards a shared
 * structure. They also disable interrupts on the current hart for the duration
 * (push_off/pop_off): otherwise a timer or device interrupt could run on a hart
 * that already holds a lock and try to take it again -> self-deadlock. */

#include <stdint.h>

#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "spinlock.h"

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

void initlock(struct spinlock *lk, const char *name)
{
    lk->locked = 0;
    lk->name = name;
    lk->cpu = 0;
}

int holding(struct spinlock *lk)
{
    return lk->locked && lk->cpu == mycpu();
}

void acquire(struct spinlock *lk)
{
    push_off(); /* disable interrupts here so we don't deadlock a handler */
    if (holding(lk))
        panic("acquire: already held");

    /* amoswap.w: atomically swap 1 in and read the old value; spin until the old
     * value is 0, meaning we won the lock. */
    while (__sync_lock_test_and_set(&lk->locked, 1) != 0)
        ;

    /* Tell the compiler and CPU not to move loads/stores of the guarded data
     * above the acquire (the amoswap carries no ordering on its own here). */
    __sync_synchronize();

    lk->cpu = mycpu();
}

void release(struct spinlock *lk)
{
    if (!holding(lk))
        panic("release: not held");

    lk->cpu = 0;

    /* Order all writes in the critical section before the unlock is visible. */
    __sync_synchronize();

    /* Atomic store of 0 with release semantics. */
    __sync_lock_release(&lk->locked);

    pop_off();
}

/* push_off/pop_off: reference-counted interrupt disable, per hart. The count and
 * the saved enable state live in the per-cpu struct, so nested acquires only
 * re-enable interrupts once the outermost lock is released. */
void push_off(void)
{
    int old = intr_get();

    intr_off();
    if (mycpu()->noff == 0)
        mycpu()->intena = old; /* remember the state before the first disable */
    mycpu()->noff += 1;
}

void pop_off(void)
{
    struct cpu *c = mycpu();

    if (intr_get())
        panic("pop_off: interrupts enabled");
    if (c->noff < 1)
        panic("pop_off: unmatched");

    c->noff -= 1;
    if (c->noff == 0 && c->intena)
        intr_on();
}
