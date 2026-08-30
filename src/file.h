#ifndef FILE_H
#define FILE_H

#include <stdint.h>

#include "fs.h"

/* An open file: a reference to an inode plus a cursor and access mode. Several
 * file descriptors (across dup/fork later) can share one struct file. */
struct file {
    enum { FD_NONE = 0, FD_INODE } type;
    int ref;            /* number of references */
    char readable;
    char writable;
    struct inode *ip;   /* backing inode (FD_INODE) */
    uint32_t off;       /* read/write cursor */
};

#define NOFILE 16 /* open files per process */

void fileinit(void);
struct file *filealloc(void);
struct file *filedup(struct file *f);
void fileclose(struct file *f);
int fileread(struct file *f, uint64_t addr, int n);  /* addr is a user VA */
int filewrite(struct file *f, uint64_t addr, int n); /* addr is a user VA */

#endif /* FILE_H */
