#include <stdint.h>

#include "kalloc.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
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

/* Prove the disk works: write a byte pattern to a block, read it back into a
 * cleared buffer, and confirm it round-trips through the virtio-blk device. */
static void disk_selftest(void)
{
    static uint8_t block[BSIZE];

    for (int i = 0; i < BSIZE; i++)
        block[i] = (uint8_t)(i ^ 0x5a);
    virtio_disk_rw(1, block, 1); /* write block 1 */

    for (int i = 0; i < BSIZE; i++)
        block[i] = 0;
    virtio_disk_rw(1, block, 0); /* read it back */

    int ok = 1;
    for (int i = 0; i < BSIZE; i++) {
        if (block[i] != (uint8_t)(i ^ 0x5a)) {
            ok = 0;
            break;
        }
    }
    kprintf("M5 disk selftest: wrote+read block 1 (%d bytes) -- %s\n", BSIZE,
            ok ? "OK" : "MISMATCH");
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
    disk_selftest();

    trap_init();
    timer_init(); /* the 100 Hz tick now drives preemption */

    userinit(); /* create the first U-mode process from embedded initcode */
    kprintf("M4: launching first user process (initcode).\n");

    scheduler(); /* returns only if every process has exited */

    kprintf("kernel_main: no runnable processes; halting.\n");
}
