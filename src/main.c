#include <stdint.h>

#include "kalloc.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "trap.h"
#include "uart.h"
#include "vm.h"

/* Prove paging is live: map a fresh page at a non-identity VA, write a
 * sentinel through the VA, and read it back through its physical address. */
static void vm_selftest(void)
{
    uint64_t testva = 0x40000000UL; /* 1 GiB: nothing is identity-mapped here */
    uint64_t sentinel = 0xdeadbeefcafef00dUL;

    void *pa = kalloc();
    if (mappages(kernel_pagetable, testva, PGSIZE, (uint64_t)pa, PTE_R | PTE_W) != 0) {
        kprintf("M2 selftest: mapping failed\n");
        return;
    }
    sfence_vma();

    *(volatile uint64_t *)testva = sentinel;
    uint64_t via_pa = *(volatile uint64_t *)pa;

    kprintf("M2 selftest: wrote %lx via VA %p, read %lx via PA %p -- %s\n",
            sentinel, (void *)testva, via_pa, pa,
            via_pa == sentinel ? "OK" : "MISMATCH");
    vmprint_walk(kernel_pagetable, testva);
}

/* A worker thread: spin without ever yielding, printing progress. Only the
 * timer preempts it, so two of these interleave purely by time-slicing. */
static void worker(void)
{
    uint64_t n = 0;
    for (;;) {
        n++;
        if (n % 50000000UL == 0)
            kprintf("thread %s: %lu\n", current->name, n / 50000000UL);
    }
}

void kernel_main(void)
{
    uart_puts("\n");
    uart_puts("tiny-riscv-os: hello from S-mode!\n");

    kinit();       /* physical page allocator */
    kvminit();     /* build the kernel page table */
    kvminithart(); /* turn on Sv39 paging */
    kprintf("M2: Sv39 paging enabled.\n");
    vm_selftest();

    trap_init();
    timer_init(); /* the 100 Hz tick now drives preemption */

    thread_create(worker, "A");
    thread_create(worker, "B");
    kprintf("M3: two threads created; entering scheduler (preemptive).\n");

    scheduler(); /* never returns */
}
