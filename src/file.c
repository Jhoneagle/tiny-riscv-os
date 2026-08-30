/* Open-file layer: a table of struct file, each a reference to an inode plus a
 * cursor, sitting between file descriptors and the inode layer. fileread /
 * filewrite bounce bytes through the kernel via copyin/copyout (user pages live
 * in the shared kernel page table, marked PTE_U). */

#include <stdint.h>

#include "file.h"
#include "fs.h"
#include "log.h"
#include "printf.h"
#include "riscv.h"
#include "spinlock.h"
#include "virtio_disk.h"
#include "vm.h"

#define NFILE 50 /* system-wide open files */

static struct spinlock ftable_lock;
static struct file ftable[NFILE];

void fileinit(void)
{
    initlock(&ftable_lock, "ftable");
}

struct file *filealloc(void)
{
    acquire(&ftable_lock);
    for (struct file *f = ftable; f < ftable + NFILE; f++) {
        if (f->ref == 0) {
            f->ref = 1;
            release(&ftable_lock);
            return f;
        }
    }
    release(&ftable_lock);
    return 0;
}

struct file *filedup(struct file *f)
{
    acquire(&ftable_lock);
    f->ref++;
    release(&ftable_lock);
    return f;
}

void fileclose(struct file *f)
{
    acquire(&ftable_lock);
    if (--f->ref > 0) {
        release(&ftable_lock);
        return;
    }
    struct file ff = *f; /* capture, then release the slot */
    f->ref = 0;
    f->type = FD_NONE;
    release(&ftable_lock);

    if (ff.type == FD_INODE) {
        begin_op();
        iput(ff.ip);
        end_op();
    }
}

int fileread(struct file *f, uint64_t addr, int n)
{
    if (!f->readable || f->type != FD_INODE)
        return -1;

    uint8_t buf[BSIZE];
    int total = 0;
    while (total < n) {
        int chunk = n - total;
        if (chunk > BSIZE)
            chunk = BSIZE;

        ilock(f->ip);
        int r = readi(f->ip, buf, f->off, (uint32_t)chunk);
        if (r > 0)
            f->off += (uint32_t)r;
        iunlock(f->ip);

        if (r < 0)
            return -1;
        if (r == 0)
            break; /* end of file */
        if (copyout(kernel_pagetable, addr + (uint64_t)total, (char *)buf, r) < 0)
            return -1;
        total += r;
        if (r < chunk)
            break; /* short read: hit EOF */
    }
    return total;
}

int filewrite(struct file *f, uint64_t addr, int n)
{
    if (!f->writable || f->type != FD_INODE)
        return -1;

    uint8_t buf[BSIZE];
    int total = 0;
    while (total < n) {
        int chunk = n - total;
        if (chunk > BSIZE)
            chunk = BSIZE;

        if (copyin(kernel_pagetable, (char *)buf, addr + (uint64_t)total,
                   (uint64_t)chunk) < 0)
            return -1;

        begin_op();
        ilock(f->ip);
        int r = writei(f->ip, buf, f->off, (uint32_t)chunk);
        if (r > 0)
            f->off += (uint32_t)r;
        iunlock(f->ip);
        end_op();

        if (r != chunk)
            return -1;
        total += r;
    }
    return total;
}
