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
    kvmmap(kernel_pagetable, VIRTIO0, VIRTIO0, VIRTIO0_SIZE, PTE_R | PTE_W);
    kvmmap(kernel_pagetable, PLIC, PLIC, PLIC_SIZE, PTE_R | PTE_W);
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

/* Translate a *user* virtual address to a physical one, refusing anything not
 * mapped, not user-accessible, or not readable. Returns 0 on any failure — the
 * caller must treat 0 as "reject" rather than dereferencing it. */
uint64_t walkaddr(pagetable_t pt, uint64_t va)
{
    if (va >= MAXVA)
        return 0;

    pte_t *pte = walk(pt, va, 0);
    if (pte == 0 || (*pte & PTE_V) == 0 || (*pte & PTE_U) == 0 || (*pte & PTE_R) == 0)
        return 0;
    return PTE2PA(*pte);
}

/* Copy len bytes from a user VA into a kernel buffer, one page at a time,
 * validating every page through walkaddr. A bad user pointer aborts the copy
 * with -1 instead of faulting the kernel. Physical pages are reachable directly
 * because the kernel identity-maps all of RAM. */
int copyin(pagetable_t pt, char *dst, uint64_t srcva, uint64_t len)
{
    while (len > 0) {
        uint64_t va0 = PGROUNDDOWN(srcva);
        uint64_t pa0 = walkaddr(pt, va0);
        if (pa0 == 0)
            return -1;

        uint64_t off = srcva - va0;
        uint64_t n = PGSIZE - off;
        if (n > len)
            n = len;

        const char *src = (const char *)(pa0 + off);
        for (uint64_t i = 0; i < n; i++)
            dst[i] = src[i];

        len -= n;
        dst += n;
        srcva = va0 + PGSIZE;
    }
    return 0;
}

/* Copy len bytes from a kernel buffer out to a user VA, validating each page
 * (must be mapped user-writable). Returns -1 on a bad destination. */
int copyout(pagetable_t pt, uint64_t dstva, char *src, uint64_t len)
{
    while (len > 0) {
        uint64_t va0 = PGROUNDDOWN(dstva);
        if (va0 >= MAXVA)
            return -1;
        pte_t *pte = walk(pt, va0, 0);
        if (pte == 0 || (*pte & PTE_V) == 0 || (*pte & PTE_U) == 0 ||
            (*pte & PTE_W) == 0)
            return -1;

        uint64_t pa0 = PTE2PA(*pte);
        uint64_t off = dstva - va0;
        uint64_t n = PGSIZE - off;
        if (n > len)
            n = len;

        char *dst = (char *)(pa0 + off);
        for (uint64_t i = 0; i < n; i++)
            dst[i] = src[i];

        len -= n;
        src += n;
        dstva = va0 + PGSIZE;
    }
    return 0;
}

/* Copy a NUL-terminated string in from a user VA into dst (at most max bytes,
 * including the terminator). Returns 0 on success, -1 on a bad address or if no
 * terminator is found within max. */
int copyinstr(pagetable_t pt, char *dst, uint64_t srcva, uint64_t max)
{
    while (max > 0) {
        uint64_t va0 = PGROUNDDOWN(srcva);
        uint64_t pa0 = walkaddr(pt, va0);
        if (pa0 == 0)
            return -1;

        uint64_t off = srcva - va0;
        uint64_t n = PGSIZE - off;
        if (n > max)
            n = max;

        const char *p = (const char *)(pa0 + off);
        while (n > 0) {
            if (*p == 0) {
                *dst = 0;
                return 0;
            }
            *dst = *p;
            dst++;
            p++;
            n--;
            max--;
        }
        srcva = va0 + PGSIZE;
    }
    return -1; /* ran out of room before the terminator */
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
