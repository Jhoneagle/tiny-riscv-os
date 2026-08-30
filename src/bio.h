#ifndef BIO_H
#define BIO_H

#include <stdint.h>

#include "virtio_disk.h" /* BSIZE */

/* A cached disk block. `data` holds the block's contents; a buffer is handed to
 * a caller "locked" (held) and must be released with brelse. */
struct buf {
    int valid;          /* has data been read from disk? */
    int assigned;       /* is this buffer bound to a block number? */
    uint32_t blockno;   /* which block it caches */
    int refcnt;         /* holders keeping it in the cache */
    int locked;         /* sleeplock: a thread is using the buffer */
    struct buf *prev, *next; /* LRU list */
    uint8_t data[BSIZE];
};

void binit(void);                 /* build the buffer pool */
struct buf *bread(uint32_t blockno); /* return a locked buffer holding the block */
void bwrite(struct buf *b);       /* write a locked buffer back to disk */
void brelse(struct buf *b);       /* release a locked buffer */

int bcache_disk_reads(void); /* count of actual disk reads (cache-miss evidence) */

void bpin(struct buf *b);   /* keep a buffer resident (log holds it until commit) */
void bunpin(struct buf *b); /* release a pin */

#endif /* BIO_H */
