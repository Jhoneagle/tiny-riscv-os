/* Write-ahead log for crash-safe filesystem writes (after xv6's log.c).
 *
 * A transaction is bracketed by begin_op / end_op. Blocks modified inside it are
 * handed to log_write, which records their numbers (and pins the buffers). When
 * the last concurrent op ends, commit() runs in two phases:
 *   1. copy the modified blocks into the log area, then write the header — the
 *      instant the header (with n > 0) hits disk, the transaction is committed;
 *   2. install: copy the log blocks to their real homes, then clear the header.
 * A crash before step 1's header write loses the whole transaction; a crash
 * after it is repaired at next boot by recover_from_log, which redoes step 2.
 * Either way a transaction is all-or-nothing. */

#include <stdint.h>

#include "bio.h"
#include "log.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "spinlock.h"
#include "virtio_disk.h"

/* On-disk header, stored in the first log block. */
struct logheader {
    int n;               /* number of blocks in the committed transaction */
    int block[LOGSIZE];  /* their home block numbers */
};

static struct log {
    struct spinlock lock; /* guards outstanding/committing/lh and the sleeps */
    int start;       /* block number of the header */
    int size;        /* total log blocks (header + data) */
    int outstanding; /* how many begin_op's have not yet end_op'd */
    int committing;  /* is commit() running? */
    struct logheader lh;
} log;

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

static void block_copy(uint8_t *dst, const uint8_t *src)
{
    for (int i = 0; i < BSIZE; i++)
        dst[i] = src[i];
}

/* Copy committed log data blocks to their home locations. */
static void install_trans(int recovering)
{
    for (int tail = 0; tail < log.lh.n; tail++) {
        struct buf *lbuf = bread(log.start + tail + 1); /* the log block */
        struct buf *dbuf = bread(log.lh.block[tail]);   /* its home */
        block_copy(dbuf->data, lbuf->data);
        bwrite(dbuf);
        if (!recovering)
            bunpin(dbuf); /* release the pin log_write took */
        brelse(lbuf);
        brelse(dbuf);
    }
}

/* Read the header from disk into the in-memory log. */
static void read_head(void)
{
    struct buf *buf = bread(log.start);
    struct logheader *lh = (struct logheader *)buf->data;
    log.lh.n = lh->n;
    for (int i = 0; i < log.lh.n; i++)
        log.lh.block[i] = lh->block[i];
    brelse(buf);
}

/* Write the in-memory header to disk. This is the commit point: once it lands
 * with n > 0, the transaction is durable. */
static void write_head(void)
{
    struct buf *buf = bread(log.start);
    struct logheader *hb = (struct logheader *)buf->data;
    hb->n = log.lh.n;
    for (int i = 0; i < log.lh.n; i++)
        hb->block[i] = log.lh.block[i];
    bwrite(buf);
    brelse(buf);
}

static void recover_from_log(void)
{
    read_head();
    install_trans(1); /* if the header showed a committed txn, redo it */
    log.lh.n = 0;
    write_head(); /* clear the log */
}

void initlog(void)
{
    initlock(&log.lock, "log");
    log.start = LOG_START;
    log.size = LOGSIZE + 1;
    log.outstanding = 0;
    log.committing = 0;
    recover_from_log();
}

void begin_op(void)
{
    acquire(&log.lock);
    for (;;) {
        if (log.committing) {
            sleep(&log, &log.lock); /* wait for the in-flight commit to finish */
        } else if (log.lh.n + (log.outstanding + 1) * MAXOPBLOCKS > LOGSIZE) {
            sleep(&log, &log.lock); /* not enough log space; wait for it to drain */
        } else {
            log.outstanding += 1;
            break;
        }
    }
    release(&log.lock);
}

/* Copy modified blocks from the cache into the log area. */
static void write_log(void)
{
    for (int tail = 0; tail < log.lh.n; tail++) {
        struct buf *to = bread(log.start + tail + 1);   /* log block */
        struct buf *from = bread(log.lh.block[tail]);   /* cached modified block */
        block_copy(to->data, from->data);
        bwrite(to);
        brelse(from);
        brelse(to);
    }
}

static void commit(void)
{
    if (log.lh.n > 0) {
        write_log();      /* stage the modified blocks in the log */
        write_head();     /* commit point: header now names them */
        install_trans(0); /* write them to their homes */
        log.lh.n = 0;
        write_head(); /* clear the log */
    }
}

void end_op(void)
{
    int do_commit = 0;

    acquire(&log.lock);
    log.outstanding -= 1;
    if (log.committing)
        panic("end_op: already committing");
    if (log.outstanding == 0) {
        do_commit = 1;
        log.committing = 1;
    } else {
        wakeup(&log); /* a begin_op may be waiting for log space */
    }
    release(&log.lock);

    if (do_commit) {
        commit(); /* runs without the log lock; does disk I/O via the cache */
        acquire(&log.lock);
        log.committing = 0;
        wakeup(&log);
        release(&log.lock);
    }
}

/* Record that buffer b is part of the current transaction. Absorbs repeat
 * writes of the same block into one log slot, and pins the buffer so it stays
 * cached until commit installs it. */
void log_write(struct buf *b)
{
    acquire(&log.lock);

    if (log.lh.n >= LOGSIZE)
        panic("log_write: transaction too big");

    int i;
    for (i = 0; i < log.lh.n; i++) {
        if (log.lh.block[i] == (int)b->blockno) /* already logged this block */
            break;
    }
    log.lh.block[i] = (int)b->blockno;
    if (i == log.lh.n) {
        bpin(b);
        log.lh.n++;
    }

    release(&log.lock);
}
