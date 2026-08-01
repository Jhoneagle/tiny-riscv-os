#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "printf.h"
#include "riscv.h"
#include "vm.h"

extern char etext[]; /* end of kernel text (from the linker script) */

pagetable_t kernel_pagetable;

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

/* Walk to the level-0 PTE for va, allocating intermediate tables if alloc. */
pte_t *walk(pagetable_t pt, uint64_t va, int alloc)
{
    if (va >= MAXVA)
        panic("walk: va out of range");

    for (int level = 2; level > 0; level--) {
        pte_t *pte = &pt[PX(level, va)];
        if (*pte & PTE_V) {
            pt = (pagetable_t)PTE2PA(*pte);
        } else {
            if (!alloc)
                return 0;
            pt = (pagetable_t)kalloc();
            if (pt == 0)
                return 0;
            *pte = PA2PTE(pt) | PTE_V;
        }
    }
    return &pt[PX(0, va)];
}

/* Map [va, va+size) to [pa, ...) with the given permission bits. */
int mappages(pagetable_t pt, uint64_t va, uint64_t size, uint64_t pa, int perm)
{
    uint64_t a = PGROUNDDOWN(va);
    uint64_t last = PGROUNDDOWN(va + size - 1);

    for (;;) {
        pte_t *pte = walk(pt, a, 1);
        if (pte == 0)
            return -1;
        if (*pte & PTE_V)
            panic("mappages: remap");
        *pte = PA2PTE(pa) | perm | PTE_V;
        if (a == last)
            break;
        a += PGSIZE;
        pa += PGSIZE;
    }
    return 0;
}

static void kvmmap(pagetable_t pt, uint64_t va, uint64_t pa, uint64_t sz, int perm)
{
    if (mappages(pt, va, sz, pa, perm) != 0)
        panic("kvmmap");
}

void kvminit(void)
{
    kernel_pagetable = (pagetable_t)kalloc();
    if (kernel_pagetable == 0)
        panic("kvminit: no memory");

    /* Device MMIO the kernel touches. */
    kvmmap(kernel_pagetable, UART0, UART0, PGSIZE, PTE_R | PTE_W);
    kvmmap(kernel_pagetable, CLINT, CLINT, CLINT_SIZE, PTE_R | PTE_W);

    /* Kernel text: read + execute. */
    kvmmap(kernel_pagetable, KERNBASE, KERNBASE, (uint64_t)etext - KERNBASE,
           PTE_R | PTE_X);

    /* Kernel data and all remaining physical RAM: read + write. */
    kvmmap(kernel_pagetable, (uint64_t)etext, (uint64_t)etext,
           PHYSTOP - (uint64_t)etext, PTE_R | PTE_W);
}

void kvminithart(void)
{
    sfence_vma();
    w_satp(MAKE_SATP(kernel_pagetable));
    sfence_vma();
}

void vmprint_walk(pagetable_t pt, uint64_t va)
{
    kprintf("walk va %p:\n", (void *)va);

    for (int level = 2; level >= 0; level--) {
        pte_t *pte = &pt[PX(level, va)];
        kprintf("  L%d idx %lu pte %lx", level, PX(level, va), *pte);
        if ((*pte & PTE_V) == 0) {
            kprintf("  (invalid)\n");
            return;
        }
        uint64_t pa = PTE2PA(*pte);
        kprintf(" -> pa %lx\n", pa);
        if (level == 0)
            break;
        pt = (pagetable_t)pa;
    }
}
