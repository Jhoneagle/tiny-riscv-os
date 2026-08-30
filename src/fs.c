/* Inode layer of the filesystem (after xv6's fs.c), on top of the buffer cache
 * and the write-ahead log. Provides the block-bitmap allocator (balloc), the
 * block map from file offset to disk block (bmap, direct + single indirect),
 * inode allocation and in-memory caching, and byte-granular readi/writei.
 *
 * Single hart: the inode table is protected by disabling interrupts for the
 * brief ref/slot bookkeeping, and each inode has a sleeplock (built on
 * sleep/wakeup) held across its disk I/O. Any function that writes the disk must
 * run inside a log transaction (begin_op/end_op). */

#include <stdint.h>

#include "bio.h"
#include "fs.h"
#include "log.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "spinlock.h"
#include "virtio_disk.h"

#define NINODE 50 /* size of the in-memory inode table */

static struct superblock sb;
static struct spinlock itable_lock; /* guards ref/inum/valid and each ip->locked */
static struct inode itable[NINODE];

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

static void mem_zero(void *p, int n)
{
    uint8_t *b = p;
    for (int i = 0; i < n; i++)
        b[i] = 0;
}

static void mem_copy(void *dst, const void *src, int n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (int i = 0; i < n; i++)
        d[i] = s[i];
}

static void readsb(struct superblock *dst)
{
    struct buf *bp = bread(1);
    mem_copy(dst, bp->data, sizeof(*dst));
    brelse(bp);
}

/* Lay down a fresh, empty filesystem on a blank disk: superblock, a cleared log
 * header, zeroed inode blocks, and a bitmap with the metadata blocks marked
 * used. Runs once, on a disk whose superblock magic is absent. Uses raw bwrite
 * (no log) since there is nothing to be crash-safe about yet. */
static void fsformat(void)
{
    uint32_t size = 1024;                          /* 1 MiB / BSIZE blocks */
    uint32_t nlog = LOGSIZE + 1;                   /* header + data blocks */
    uint32_t ninodes = 200;
    uint32_t ninodeblocks = ninodes / IPB + 1;
    uint32_t logstart = LOG_START;
    uint32_t inodestart = logstart + nlog;
    uint32_t nbitmap = size / BPB + 1;
    uint32_t bmapstart = inodestart + ninodeblocks;
    uint32_t datastart = bmapstart + nbitmap;

    struct buf *bp = bread(1);
    mem_zero(bp->data, BSIZE);
    struct superblock *s = (struct superblock *)bp->data;
    s->magic = FSMAGIC;
    s->size = size;
    s->nblocks = size - datastart;
    s->ninodes = ninodes;
    s->nlog = nlog;
    s->logstart = logstart;
    s->inodestart = inodestart;
    s->bmapstart = bmapstart;
    bwrite(bp);
    brelse(bp);

    /* Clear the log header. */
    bp = bread(logstart);
    mem_zero(bp->data, BSIZE);
    bwrite(bp);
    brelse(bp);

    /* Zero the inode blocks (every inode starts free). */
    for (uint32_t b = inodestart; b < bmapstart; b++) {
        bp = bread(b);
        mem_zero(bp->data, BSIZE);
        bwrite(bp);
        brelse(bp);
    }

    /* Root directory: inode ROOTINO of type T_DIR, whose single data block
     * (the first data block) holds the "." and ".." entries pointing at itself. */
    uint32_t rootdata = datastart;

    bp = bread(inodestart); /* inode ROOTINO lives in the first inode block */
    struct dinode *rdip = (struct dinode *)bp->data + ROOTINO % IPB;
    rdip->type = T_DIR;
    rdip->nlink = 1;
    rdip->size = 2 * sizeof(struct dirent);
    rdip->addrs[0] = rootdata;
    bwrite(bp);
    brelse(bp);

    bp = bread(rootdata);
    mem_zero(bp->data, BSIZE);
    struct dirent *de = (struct dirent *)bp->data;
    de[0].inum = ROOTINO;
    de[0].name[0] = '.';
    de[1].inum = ROOTINO;
    de[1].name[0] = '.';
    de[1].name[1] = '.';
    bwrite(bp);
    brelse(bp);

    /* Bitmap: mark the metadata blocks and the root's data block used. */
    bp = bread(bmapstart);
    mem_zero(bp->data, BSIZE);
    for (uint32_t b = 0; b <= rootdata; b++)
        bp->data[b / 8] |= (uint8_t)(1 << (b % 8));
    bwrite(bp);
    brelse(bp);
}

void fsinit(void)
{
    initlock(&itable_lock, "itable");
    readsb(&sb);
    if (sb.magic != FSMAGIC) {
        kprintf("fs: blank disk -- formatting\n");
        fsformat();
        readsb(&sb);
    }
    if (sb.magic != FSMAGIC)
        panic("fsinit: bad superblock");

    kprintf("fs: size=%u nblocks=%u ninodes=%u inodestart=%u bmapstart=%u\n",
            sb.size, sb.nblocks, sb.ninodes, sb.inodestart, sb.bmapstart);

    initlog();
}

/* Allocate a zeroed data block and return its number. */
static uint32_t balloc(void)
{
    for (uint32_t b = 0; b < sb.size; b += BPB) {
        struct buf *bp = bread(BBLOCK(b, sb));
        for (uint32_t bi = 0; bi < BPB && b + bi < sb.size; bi++) {
            uint8_t m = (uint8_t)(1 << (bi % 8));
            if ((bp->data[bi / 8] & m) == 0) { /* free */
                bp->data[bi / 8] |= m;
                log_write(bp);
                brelse(bp);

                struct buf *bz = bread(b + bi);
                mem_zero(bz->data, BSIZE);
                log_write(bz);
                brelse(bz);
                return b + bi;
            }
        }
        brelse(bp);
    }
    panic("balloc: out of blocks");
    return 0;
}

/* Return the disk block for the bn-th block of ip, allocating as needed. */
static uint32_t bmap(struct inode *ip, uint32_t bn)
{
    if (bn < NDIRECT) {
        uint32_t addr = ip->addrs[bn];
        if (addr == 0) {
            addr = balloc();
            ip->addrs[bn] = addr;
        }
        return addr;
    }

    bn -= NDIRECT;
    if (bn < NINDIRECT) {
        uint32_t ind = ip->addrs[NDIRECT];
        if (ind == 0) {
            ind = balloc();
            ip->addrs[NDIRECT] = ind;
        }
        struct buf *bp = bread(ind);
        uint32_t *a = (uint32_t *)bp->data;
        uint32_t addr = a[bn];
        if (addr == 0) {
            addr = balloc();
            a[bn] = addr;
            log_write(bp);
        }
        brelse(bp);
        return addr;
    }

    panic("bmap: block number out of range");
    return 0;
}

struct inode *iget(uint32_t inum)
{
    acquire(&itable_lock);

    struct inode *empty = 0;
    for (struct inode *ip = itable; ip < itable + NINODE; ip++) {
        if (ip->ref > 0 && ip->inum == inum) {
            ip->ref++;
            release(&itable_lock);
            return ip;
        }
        if (empty == 0 && ip->ref == 0)
            empty = ip;
    }
    if (empty == 0)
        panic("iget: no free inode slots");

    empty->inum = inum;
    empty->ref = 1;
    empty->valid = 0;
    release(&itable_lock);
    return empty;
}

struct inode *ialloc(int16_t type)
{
    for (uint32_t inum = 1; inum < sb.ninodes; inum++) {
        struct buf *bp = bread(IBLOCK(inum, sb));
        struct dinode *dip = (struct dinode *)bp->data + inum % IPB;
        if (dip->type == 0) { /* free */
            mem_zero(dip, sizeof(*dip));
            dip->type = type;
            log_write(bp); /* mark it allocated on disk */
            brelse(bp);
            return iget(inum);
        }
        brelse(bp);
    }
    panic("ialloc: no free inodes");
    return 0;
}

void iupdate(struct inode *ip)
{
    struct buf *bp = bread(IBLOCK(ip->inum, sb));
    struct dinode *dip = (struct dinode *)bp->data + ip->inum % IPB;
    dip->type = ip->type;
    dip->major = ip->major;
    dip->minor = ip->minor;
    dip->nlink = ip->nlink;
    dip->size = ip->size;
    mem_copy(dip->addrs, ip->addrs, sizeof(ip->addrs));
    log_write(bp);
    brelse(bp);
}

void ilock(struct inode *ip)
{
    if (ip == 0 || ip->ref < 1)
        panic("ilock: bad inode");

    acquire(&itable_lock);
    while (ip->locked)
        sleep(ip, &itable_lock);
    ip->locked = 1;
    release(&itable_lock);

    if (!ip->valid) {
        struct buf *bp = bread(IBLOCK(ip->inum, sb));
        struct dinode *dip = (struct dinode *)bp->data + ip->inum % IPB;
        ip->type = dip->type;
        ip->major = dip->major;
        ip->minor = dip->minor;
        ip->nlink = dip->nlink;
        ip->size = dip->size;
        mem_copy(ip->addrs, dip->addrs, sizeof(ip->addrs));
        brelse(bp);
        ip->valid = 1;
        if (ip->type == 0)
            panic("ilock: inode with no type");
    }
}

void iunlock(struct inode *ip)
{
    if (ip == 0 || !ip->locked || ip->ref < 1)
        panic("iunlock: bad inode");

    acquire(&itable_lock);
    ip->locked = 0;
    wakeup(ip);
    release(&itable_lock);
}

void iput(struct inode *ip)
{
    acquire(&itable_lock);
    ip->ref--; /* no delete-on-last-ref yet; that arrives with unlink */
    release(&itable_lock);
}

int readi(struct inode *ip, uint8_t *dst, uint32_t off, uint32_t n)
{
    if (off > ip->size)
        return 0;
    if (off + n > ip->size)
        n = ip->size - off;

    uint32_t tot = 0;
    while (tot < n) {
        struct buf *bp = bread(bmap(ip, off / BSIZE));
        uint32_t m = BSIZE - off % BSIZE;
        if (m > n - tot)
            m = n - tot;
        mem_copy(dst, bp->data + off % BSIZE, m);
        brelse(bp);
        tot += m;
        off += m;
        dst += m;
    }
    return (int)n;
}

int writei(struct inode *ip, uint8_t *src, uint32_t off, uint32_t n)
{
    if (off + n > MAXFILE * BSIZE)
        return -1;

    uint32_t tot = 0;
    while (tot < n) {
        struct buf *bp = bread(bmap(ip, off / BSIZE));
        uint32_t m = BSIZE - off % BSIZE;
        if (m > n - tot)
            m = n - tot;
        mem_copy(bp->data + off % BSIZE, src, m);
        log_write(bp);
        brelse(bp);
        tot += m;
        off += m;
        src += m;
    }

    if (off > ip->size)
        ip->size = off;
    iupdate(ip); /* size and any newly allocated addrs */
    return (int)n;
}

/* --- directories and pathnames --- */

/* Compare two directory-entry names (bounded by DIRSIZ). 0 == equal. */
static int namecmp(const char *a, const char *b)
{
    for (int i = 0; i < DIRSIZ; i++) {
        if (a[i] != b[i])
            return 1;
        if (a[i] == 0)
            return 0;
    }
    return 0;
}

/* Copy a name into a DIRSIZ field, zero-padding the remainder. */
static void namecopy(char *dst, const char *name)
{
    int i = 0;
    for (; i < DIRSIZ && name[i]; i++)
        dst[i] = name[i];
    for (; i < DIRSIZ; i++)
        dst[i] = 0;
}

/* Look up `name` in directory dp (which must be locked). Returns the inode (ref
 * bumped, unlocked), and its byte offset via poff if non-null; 0 if absent. */
struct inode *dirlookup(struct inode *dp, const char *name, uint32_t *poff)
{
    if (dp->type != T_DIR)
        panic("dirlookup: not a directory");

    struct dirent de;
    for (uint32_t off = 0; off < dp->size; off += sizeof(de)) {
        if (readi(dp, (uint8_t *)&de, off, sizeof(de)) != (int)sizeof(de))
            panic("dirlookup: readi");
        if (de.inum == 0)
            continue;
        if (namecmp(name, de.name) == 0) {
            if (poff)
                *poff = off;
            return iget(de.inum);
        }
    }
    return 0;
}

/* Add an entry (name -> inum) to directory dp (locked). Returns -1 if the name
 * already exists. Must run inside a log transaction. */
int dirlink(struct inode *dp, const char *name, uint32_t inum)
{
    struct inode *ip = dirlookup(dp, name, 0);
    if (ip != 0) {
        iput(ip);
        return -1;
    }

    /* Find an empty slot, or append past the end. */
    struct dirent de;
    uint32_t off;
    for (off = 0; off < dp->size; off += sizeof(de)) {
        if (readi(dp, (uint8_t *)&de, off, sizeof(de)) != (int)sizeof(de))
            panic("dirlink: readi");
        if (de.inum == 0)
            break;
    }
    namecopy(de.name, name);
    de.inum = (uint16_t)inum;
    if (writei(dp, (uint8_t *)&de, off, sizeof(de)) != (int)sizeof(de))
        panic("dirlink: writei");
    return 0;
}

/* Copy the next path element into name, returning the rest of the path (or 0
 * when there are no more elements). "/a//b" -> "a", "b". */
static const char *skipelem(const char *path, char *name)
{
    while (*path == '/')
        path++;
    if (*path == 0)
        return 0;

    const char *s = path;
    while (*path != '/' && *path != 0)
        path++;

    int len = (int)(path - s);
    if (len >= DIRSIZ)
        len = DIRSIZ;
    for (int i = 0; i < len; i++)
        name[i] = s[i];
    if (len < DIRSIZ)
        name[len] = 0;

    while (*path == '/')
        path++;
    return path;
}

/* Resolve an absolute path. If parent is set, stop at the second-to-last element
 * and return that directory (with the final element copied into name). Returns
 * the inode unlocked with a reference held, or 0 on failure. */
static struct inode *namex(const char *path, int parent, char *name)
{
    if (*path != '/')
        return 0; /* only absolute paths for now (no current directory yet) */

    struct inode *ip = iget(ROOTINO);
    struct inode *next;

    while ((path = skipelem(path, name)) != 0) {
        ilock(ip);
        if (ip->type != T_DIR) {
            iunlock(ip);
            iput(ip);
            return 0;
        }
        if (parent && *path == 0) { /* stop one level up */
            iunlock(ip);
            return ip;
        }
        next = dirlookup(ip, name, 0);
        if (next == 0) {
            iunlock(ip);
            iput(ip);
            return 0;
        }
        iunlock(ip);
        iput(ip);
        ip = next;
    }

    if (parent) {
        iput(ip);
        return 0;
    }
    return ip;
}

struct inode *namei(const char *path)
{
    char name[DIRSIZ];
    return namex(path, 0, name);
}

struct inode *nameiparent(const char *path, char *name)
{
    return namex(path, 1, name);
}
