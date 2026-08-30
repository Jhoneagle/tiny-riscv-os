#ifndef FS_H
#define FS_H

#include <stdint.h>

#include "virtio_disk.h" /* BSIZE */

/* On-disk filesystem format (after xv6). Block 0 is unused (boot), block 1 is
 * the superblock, then the log, inode blocks, the block bitmap, and finally the
 * data blocks. All multi-byte fields are little-endian, matching the host that
 * formats the image and the RISC-V target that reads it. */

#define ROOTINO 1          /* inode number of the root directory */
#define FSMAGIC 0x10203040 /* superblock magic */

#define NDIRECT   12
#define NINDIRECT (BSIZE / sizeof(uint32_t)) /* addresses per indirect block */
#define MAXFILE   (NDIRECT + NINDIRECT)      /* max file size in blocks */

/* inode types */
#define T_DIR  1
#define T_FILE 2
#define T_DEV  3

struct superblock {
    uint32_t magic;      /* FSMAGIC */
    uint32_t size;       /* total number of blocks */
    uint32_t nblocks;    /* number of data blocks */
    uint32_t ninodes;    /* number of inodes */
    uint32_t nlog;       /* number of log blocks */
    uint32_t logstart;   /* first log block */
    uint32_t inodestart; /* first inode block */
    uint32_t bmapstart;  /* first bitmap block */
};

/* On-disk inode. */
struct dinode {
    int16_t type;                 /* 0 = free, else T_DIR/T_FILE/T_DEV */
    int16_t major;                /* device inodes only */
    int16_t minor;
    int16_t nlink;                /* directory entries referring to this inode */
    uint32_t size;                /* size in bytes */
    uint32_t addrs[NDIRECT + 1];  /* data block addresses (last is indirect) */
};

/* inodes per block, and the block holding inode i. */
#define IPB           (BSIZE / sizeof(struct dinode))
#define IBLOCK(i, sb) ((sb).inodestart + (i) / IPB)

/* bitmap bits per block, and the bitmap block holding the bit for block b. */
#define BPB           (BSIZE * 8)
#define BBLOCK(b, sb) ((sb).bmapstart + (b) / BPB)

/* Directory entry. */
#define DIRSIZ 14
struct dirent {
    uint16_t inum;
    char name[DIRSIZ];
};

/* In-memory copy of an active inode. */
struct inode {
    uint32_t inum; /* inode number */
    int ref;       /* table references */
    int valid;     /* has it been read from disk? */
    int locked;    /* sleeplock: a thread is using it */
    /* copy of the on-disk inode, valid once `valid` is set */
    int16_t type;
    int16_t major, minor;
    int16_t nlink;
    uint32_t size;
    uint32_t addrs[NDIRECT + 1];
};

/* Inode layer (fs.c). Callers that modify the disk must be inside a log
 * transaction (begin_op/end_op). */
void fsinit(void);            /* read superblock (format if blank) + start log */
struct inode *ialloc(int16_t type); /* allocate an inode of the given type */
struct inode *iget(uint32_t inum);  /* get the in-memory inode for inum */
void ilock(struct inode *ip);       /* lock + read from disk if needed */
void iunlock(struct inode *ip);
void iput(struct inode *ip);        /* drop a reference */
void iupdate(struct inode *ip);     /* write the in-memory inode back to disk */
int readi(struct inode *ip, uint8_t *dst, uint32_t off, uint32_t n);
int writei(struct inode *ip, uint8_t *src, uint32_t off, uint32_t n);

/* Directories and pathnames. */
struct inode *dirlookup(struct inode *dp, const char *name, uint32_t *poff);
int dirlink(struct inode *dp, const char *name, uint32_t inum);
struct inode *namei(const char *path);            /* resolve an absolute path */
struct inode *nameiparent(const char *path, char *name); /* its parent dir */

#endif /* FS_H */
