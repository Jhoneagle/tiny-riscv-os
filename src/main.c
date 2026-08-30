#include <stdint.h>

#include "bio.h"
#include "fs.h"
#include "kalloc.h"
#include "log.h"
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

/* Kernel init thread: mount the filesystem (which does disk I/O and so must run
 * in a thread, not in kernel_main before the scheduler), then launch the first
 * user process and wait for it. When it exits, power off — a stand-in for a real
 * init that would loop forever reaping children. */
static void init_thread(void)
{
    fsinit(); /* read/format the superblock and start the log */

    struct proc *up = userinit();
    if (up == 0) {
        kprintf("init: could not create user process\n");
        sbi_shutdown();
    }

    while (up->state != DEAD) /* let the user process run to completion */
        yield();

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

    thread_create(init_thread, "init"); /* mounts fs, then launches user proc */

    scheduler(); /* runs procs; idles with interrupts on; never returns */
}
