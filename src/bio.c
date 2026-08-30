/* Buffer cache: a small fixed pool of in-memory copies of disk blocks, sitting
 * between the filesystem and the virtio-blk driver. It (a) avoids re-reading a
 * block that is already in memory, and (b) serializes access to each block so
 * two threads never touch the same block at once.
 *
 * bcache_lock is a spinlock guarding the whole cache structure (the LRU list,
 * refcnts, and each buffer's `locked` flag). Each buffer also acts as a
 * sleeplock: bget sets b->locked under bcache_lock, then releases the spinlock
 * so the — possibly sleeping — disk I/O runs without blocking other buffers;
 * brelse clears it and wakes any waiter. */

#include <stdint.h>

#include "bio.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "spinlock.h"
#include "virtio_disk.h"

#define NBUF 30 /* >= LOGSIZE so a whole transaction's pinned buffers fit */

static struct spinlock bcache_lock;
static struct buf bufs[NBUF];
static struct buf head; /* sentinel of the LRU doubly-linked list */
static int disk_reads;  /* how many times we actually hit the disk */

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

void binit(void)
{
    initlock(&bcache_lock, "bcache");
    head.prev = &head;
    head.next = &head;
    for (struct buf *b = bufs; b < bufs + NBUF; b++) {
        b->next = head.next;
        b->prev = &head;
        head.next->prev = b;
        head.next = b;
    }
}

/* Find the cached buffer for blockno, or recycle the least-recently-used free
 * one. Returns it holding the buffer's sleeplock, with refcnt bumped. */
static struct buf *bget(uint32_t blockno)
{
    struct buf *b;

    acquire(&bcache_lock);

    /* Already cached? */
    for (b = head.next; b != &head; b = b->next) {
        if (b->assigned && b->blockno == blockno) {
            b->refcnt++;
            while (b->locked) /* another holder: wait for the sleeplock */
                sleep(b, &bcache_lock);
            b->locked = 1;
            release(&bcache_lock);
            return b;
        }
    }

    /* Not cached: recycle the LRU buffer with no holders (scan from the tail). */
    for (b = head.prev; b != &head; b = b->prev) {
        if (b->refcnt == 0) {
            b->assigned = 1;
            b->blockno = blockno;
            b->valid = 0;
            b->refcnt = 1;
            b->locked = 1; /* free (refcnt 0) => not held, so take it directly */
            release(&bcache_lock);
            return b;
        }
    }

    panic("bget: no free buffers");
    return 0; /* unreachable */
}

struct buf *bread(uint32_t blockno)
{
    struct buf *b = bget(blockno);
    if (!b->valid) {
        virtio_disk_rw(blockno, b->data, 0); /* read from disk */
        b->valid = 1;
        disk_reads++;
    }
    return b;
}

void bwrite(struct buf *b)
{
    virtio_disk_rw(b->blockno, b->data, 1); /* write-through to disk */
}

void brelse(struct buf *b)
{
    acquire(&bcache_lock);
    b->locked = 0; /* release the sleeplock */
    wakeup(b);
    b->refcnt--;
    if (b->refcnt == 0) {
        /* No holders: move to the head so it is the last to be recycled. */
        b->next->prev = b->prev;
        b->prev->next = b->next;
        b->next = head.next;
        b->prev = &head;
        head.next->prev = b;
        head.next = b;
    }
    release(&bcache_lock);
}

int bcache_disk_reads(void)
{
    return disk_reads;
}

/* Pin/unpin: bump or drop refcnt without releasing the buffer, so the log can
 * keep a modified buffer resident in the cache until its transaction commits. */
void bpin(struct buf *b)
{
    acquire(&bcache_lock);
    b->refcnt++;
    release(&bcache_lock);
}

void bunpin(struct buf *b)
{
    acquire(&bcache_lock);
    b->refcnt--;
    release(&bcache_lock);
}
