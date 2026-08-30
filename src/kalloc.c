#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"

extern char __kernel_end[]; /* first address past the kernel image (linker) */

/* Each free page holds a pointer to the next; the page itself is the node. */
struct run {
    struct run *next;
};

static struct spinlock kmem_lock;
static struct run *freelist;

static void freerange(void *start, void *end)
{
    char *p = (char *)PGROUNDUP((uint64_t)start);
    for (; p + PGSIZE <= (char *)end; p += PGSIZE)
        kfree(p);
}

void kinit(void)
{
    initlock(&kmem_lock, "kmem");
    freerange(__kernel_end, (void *)PHYSTOP);
}

void kfree(void *pa)
{
    struct run *r;

    /* Poison freed pages so stale reads are obvious. */
    for (int i = 0; i < PGSIZE; i++)
        ((char *)pa)[i] = 1;

    r = (struct run *)pa;
    acquire(&kmem_lock);
    r->next = freelist;
    freelist = r;
    release(&kmem_lock);
}

void *kalloc(void)
{
    acquire(&kmem_lock);
    struct run *r = freelist;
    if (r != 0)
        freelist = r->next;
    release(&kmem_lock);
    if (r == 0)
        return 0;

    for (int i = 0; i < PGSIZE; i++)
        ((char *)r)[i] = 0; /* hand out a zeroed page (page tables need it) */

    return (void *)r;
}
