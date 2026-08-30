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

/* Number of blocks the inode test writes: past NDIRECT (12) so the indirect
 * block is exercised too. */
#define FS_TEST_BLOCKS 13

static uint8_t fs_buf[BSIZE];

/* The byte a given (block, offset) should hold in the inode test. */
static uint8_t fs_pattern(int blk, int i)
{
    return (uint8_t)((blk * 7 + i) & 0xff);
}

/* Kernel thread that exercises the inode layer: format/mount the filesystem,
 * allocate a file inode, write FS_TEST_BLOCKS blocks through writei (spanning
 * the direct/indirect boundary), then read them back and verify. Each write is
 * its own log transaction so no single commit exceeds the log size. Powers off
 * when done. */
static void fs_test(void)
{
    fsinit(); /* read/format the superblock and start the log (does disk I/O) */

    begin_op();
    struct inode *ip = ialloc(T_FILE);
    end_op();

    ilock(ip);
    ip->nlink = 1;
    begin_op();
    iupdate(ip);
    end_op();

    for (int blk = 0; blk < FS_TEST_BLOCKS; blk++) {
        for (int i = 0; i < BSIZE; i++)
            fs_buf[i] = fs_pattern(blk, i);
        begin_op();
        writei(ip, fs_buf, (uint32_t)blk * BSIZE, BSIZE);
        end_op();
    }

    uint32_t inum = ip->inum;
    uint32_t size = ip->size;
    iunlock(ip);
    iput(ip);

    /* Re-fetch the inode from scratch and read every block back. */
    struct inode *rp = iget(inum);
    ilock(rp);
    int ok = 1;
    for (int blk = 0; blk < FS_TEST_BLOCKS && ok; blk++) {
        readi(rp, fs_buf, (uint32_t)blk * BSIZE, BSIZE);
        for (int i = 0; i < BSIZE; i++) {
            if (fs_buf[i] != fs_pattern(blk, i)) {
                ok = 0;
                break;
            }
        }
    }
    iunlock(rp);
    iput(rp);

    kprintf("fs: inode %u write+read %d blocks (size=%u) -- %s\n", inum,
            FS_TEST_BLOCKS, size, ok ? "OK" : "MISMATCH");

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

    thread_create(fs_test, "fstest"); /* write-ahead log proof */
    userinit();                       /* the first U-mode process */

    scheduler(); /* runs procs; idles with interrupts on; never returns */
}
