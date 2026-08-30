#include <stdint.h>

#include "bio.h"
#include "kalloc.h"
#include "plic.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "sbi.h"
#include "trap.h"
#include "uart.h"
#include "virtio_disk.h"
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

/* A kernel thread that exercises the buffer cache over the disk: write a byte
 * pattern to a block through the cache, then read it back. The write-back goes
 * to disk via virtio (interrupt-driven); the read-back is a cache hit, so only
 * one disk read happens across the two breads. Powers off when done. */
static void disk_test(void)
{
    struct buf *b = bread(2); /* cache miss: one disk read */
    for (int i = 0; i < BSIZE; i++)
        b->data[i] = (uint8_t)(i ^ 0xa5);
    bwrite(b); /* write-through to disk */
    brelse(b);

    b = bread(2); /* cache hit: no disk read */
    int ok = 1;
    for (int i = 0; i < BSIZE; i++) {
        if (b->data[i] != (uint8_t)(i ^ 0xa5)) {
            ok = 0;
            break;
        }
    }
    brelse(b);

    kprintf("buffer cache: block 2 write+read -- %s (disk reads=%d for 2 breads)\n",
            ok ? "OK" : "MISMATCH", bcache_disk_reads());

    sbi_shutdown();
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

    virtio_disk_init(); /* bring up the virtio-blk disk */
    binit();            /* build the buffer cache over it */
    plicinit();         /* route device IRQs... */
    plicinithart();     /* ...to this hart's S-mode external line */

    trap_init();
    timer_init(); /* the 100 Hz tick drives preemption */

    thread_create(disk_test, "disktest"); /* interrupt-driven disk I/O proof */
    userinit();                           /* the first U-mode process */

    scheduler(); /* runs procs; idles with interrupts on; never returns */
}
