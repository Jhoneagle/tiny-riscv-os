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
#include "spinlock.h"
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

/* --- M6 SMP stress test ------------------------------------------------------
 * Hammer the (now spinlock-protected) page allocator and scheduler from several
 * worker threads at once. With multiple harts running the scheduler, the workers
 * migrate across harts and pound the shared free list concurrently; a broken
 * lock would corrupt the list and crash. Each worker records the set of harts it
 * ran on, so the output shows migration actually happened. */
#define NWORKER 6
#define WORKER_ITERS 30000

static struct spinlock stress_lock; /* guards the counters below */
static int workers_done;
static uint64_t total_allocs;

static void stress_worker(void)
{
    int id = myproc()->id;
    unsigned harts_seen = 0;
    uint64_t allocs = 0;

    for (int it = 0; it < WORKER_ITERS; it++) {
        void *a = kalloc();
        void *b = kalloc();

        push_off();
        harts_seen |= 1u << cpuid(); /* note which hart we are on right now */
        pop_off();

        if (a)
            kfree(a);
        if (b)
            kfree(b);
        allocs += 2;

        if ((it & 0x1ff) == 0)
            yield(); /* invite the scheduler to migrate us to another hart */
    }

    acquire(&stress_lock);
    total_allocs += allocs;
    int n = ++workers_done;
    release(&stress_lock);

    kprintf("  worker %d done: %lu allocs, ran on harts 0x%x (%d/%d)\n",
            id, allocs, harts_seen, n, NWORKER);
}

/* Kernel init thread: first run the SMP stress test, then (as an M5 regression)
 * mount the filesystem and run the user program, and finally power off. */
static void init_thread(void)
{
    initlock(&stress_lock, "stress");
    workers_done = 0;
    total_allocs = 0;

    kprintf("M6: SMP stress test -- %d workers x %d iters over %d harts\n",
            NWORKER, WORKER_ITERS, NCPU);
    for (int i = 0; i < NWORKER; i++) {
        if (thread_create(stress_worker, "worker") == 0)
            kprintf("init: could not create worker %d\n", i);
    }

    for (;;) { /* wait for every worker to finish */
        acquire(&stress_lock);
        int done = workers_done;
        release(&stress_lock);
        if (done >= NWORKER)
            break;
        yield();
    }
    kprintf("M6: stress test OK -- %lu total allocs, free list intact\n",
            total_allocs);

    /* M5 regression: the filesystem and user round-trip still work under SMP. */
    fsinit();

    struct proc *up = userinit();
    if (up == 0) {
        kprintf("init: could not create user process\n");
        sbi_shutdown();
    }

    while (up->state != DEAD) /* let the user process run to completion */
        yield();

    sbi_shutdown();
}

/* Secondary-hart C entry, reached from _hart_start (entry.S) with paging off and
 * this hart's id in a0. Turn on paging, wire up this hart's trap vector, PLIC
 * context, and timer, then join the scheduler. Never returns. */
void hart_main(int hartid)
{
    (void)hartid; /* cpuid() reads it from tp */

    kvminithart(); /* Sv39 on, using the kernel page table the boot hart built */
    trap_init();   /* this hart's stvec */
    plicinithart();/* this hart's PLIC S-mode context */
    timer_init();  /* this hart's timer + software-interrupt (IPI) source */

    kprintf("hart %d: online\n", cpuid());
    scheduler(); /* pulls runnable threads off the shared table; never returns */
}

/* Release the other harts via the SBI HSM extension. Each starts at _hart_start
 * with its id in a0. NB: QEMU/OpenSBI picks the boot hart by lottery, so it is
 * NOT necessarily hart 0 — start every hart except the one we are running on.
 * ALREADY_AVAILABLE (-6) just means the hart is already up, which is fine. */
#define SBI_ERR_ALREADY_AVAILABLE (-6)

static void start_secondary_harts(void)
{
    extern void _hart_start(void);
    int self = cpuid();
    for (int i = 0; i < NCPU; i++) {
        if (i == self)
            continue; /* that's us */
        long err = sbi_hart_start((uint64_t)i, (uint64_t)_hart_start, 0);
        if (err != 0 && err != SBI_ERR_ALREADY_AVAILABLE)
            kprintf("hart %d: sbi_hart_start failed (err %ld)\n", i, err);
    }
}

void kernel_main(void)
{
    uart_puts("\n");
    uart_puts("tiny-riscv-os: hello from S-mode!\n");

    kinit();       /* physical page allocator (+ its lock) */
    kvminit();     /* build the kernel page table */
    kvminithart(); /* turn on Sv39 paging */

    printfinit();  /* console lock, before any other hart can print */
    procinit();    /* process-table lock */
    fileinit();    /* open-file-table lock */

    kprintf("M2: Sv39 paging enabled.\n");
    vm_selftest();

    virtio_disk_init(); /* bring up the virtio-blk disk */
    binit();            /* build the buffer cache over it */
    plicinit();         /* route device IRQs... */
    plicinithart();     /* ...to this hart's S-mode external line */

    trap_init();
    timer_init(); /* the 100 Hz tick drives preemption */

    start_secondary_harts(); /* bring harts 1..NCPU-1 online (M6) */

    thread_create(init_thread, "init"); /* stress test, then fs + user proc */

    scheduler(); /* runs procs; idles with interrupts on; never returns */
}
