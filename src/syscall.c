#include <stdint.h>

#include "fcntl.h"
#include "file.h"
#include "fs.h"
#include "log.h"
#include "printf.h"
#include "proc.h"
#include "syscall.h"
#include "uart.h"
#include "vm.h"

/* --- argument helpers: pull syscall arguments from the trapframe --- */

static uint64_t arg_raw(int n)
{
    struct trapframe *tf = myproc()->trapframe;
    switch (n) {
    case 0: return tf->a0;
    case 1: return tf->a1;
    case 2: return tf->a2;
    case 3: return tf->a3;
    case 4: return tf->a4;
    default: return tf->a5;
    }
}

static int arg_int(int n)
{
    return (int)arg_raw(n);
}

/* Fetch the fd in argument n and the open file it names. Returns -1 on a bad
 * fd, else 0 and sets *pf (and *pfd if non-null). */
static int arg_fd(int n, int *pfd, struct file **pf)
{
    int fd = arg_int(n);
    if (fd < 0 || fd >= NOFILE)
        return -1;
    struct file *f = myproc()->ofile[fd];
    if (f == 0)
        return -1;
    if (pfd)
        *pfd = fd;
    *pf = f;
    return 0;
}

/* Copy the NUL-terminated string argument n into buf (size max). */
static int arg_str(int n, char *buf, int max)
{
    uint64_t uaddr = arg_raw(n);
    return copyinstr(kernel_pagetable, buf, uaddr, (uint64_t)max);
}

/* Install f in the lowest free descriptor of the current process. */
static int fdalloc(struct file *f)
{
    for (int fd = 0; fd < NOFILE; fd++) {
        if (myproc()->ofile[fd] == 0) {
            myproc()->ofile[fd] = f;
            return fd;
        }
    }
    return -1;
}

/* --- syscalls --- */

/* write(fd, buf, n). fd 1/2 go to the console; any other open fd is a file. */
static uint64_t sys_write(void)
{
    int fd = arg_int(0);
    uint64_t uaddr = arg_raw(1);
    int n = arg_int(2);

    if (fd >= 0 && fd < NOFILE && myproc()->ofile[fd] != 0)
        return (uint64_t)filewrite(myproc()->ofile[fd], uaddr, n);

    if (fd != 1 && fd != 2)
        return (uint64_t)-1;

    /* Console: bounce through the kernel so a bad pointer can't fault us. */
    char buf[128];
    int written = 0;
    while (written < n) {
        int chunk = n - written;
        if (chunk > (int)sizeof(buf))
            chunk = sizeof(buf);
        if (copyin(kernel_pagetable, buf, uaddr + (uint64_t)written,
                   (uint64_t)chunk) < 0) {
            kprintf("sys_write: rejected bad user pointer %p\n",
                    (void *)(uaddr + written));
            return (uint64_t)-1;
        }
        for (int i = 0; i < chunk; i++)
            uart_putc(buf[i]);
        written += chunk;
    }
    return (uint64_t)written;
}

static uint64_t sys_read(void)
{
    struct file *f;
    if (arg_fd(0, 0, &f) < 0)
        return (uint64_t)-1;
    uint64_t uaddr = arg_raw(1);
    int n = arg_int(2);
    return (uint64_t)fileread(f, uaddr, n);
}

static uint64_t sys_close(void)
{
    int fd;
    struct file *f;
    if (arg_fd(0, &fd, &f) < 0)
        return (uint64_t)-1;
    myproc()->ofile[fd] = 0;
    fileclose(f);
    return 0;
}

/* Create a new file (or directory entry) named by path. Returns the inode
 * locked, or 0 on failure. Must be called inside a transaction. */
static struct inode *create(const char *path, int16_t type)
{
    char name[DIRSIZ];
    struct inode *dp = nameiparent(path, name);
    if (dp == 0)
        return 0;

    ilock(dp);

    struct inode *ip = dirlookup(dp, name, 0);
    if (ip != 0) { /* already exists */
        iunlock(dp);
        iput(dp);
        ilock(ip);
        return ip;
    }

    ip = ialloc(type);
    ilock(ip);
    ip->nlink = 1;
    iupdate(ip);

    if (dirlink(dp, name, ip->inum) < 0) {
        iunlock(dp);
        iput(dp);
        return 0;
    }

    iunlock(dp);
    iput(dp);
    return ip;
}

/* open(path, flags). O_CREATE makes the file if absent; the returned fd's file
 * cursor starts at 0. */
static uint64_t sys_open(void)
{
    char path[128];
    if (arg_str(0, path, sizeof(path)) < 0)
        return (uint64_t)-1;
    int flags = arg_int(1);

    struct inode *ip;
    begin_op();
    if (flags & O_CREATE) {
        ip = create(path, T_FILE);
        if (ip == 0) {
            end_op();
            return (uint64_t)-1;
        }
    } else {
        ip = namei(path);
        if (ip == 0) {
            end_op();
            return (uint64_t)-1;
        }
        ilock(ip);
    }

    struct file *f = filealloc();
    int fd = f ? fdalloc(f) : -1;
    if (f == 0 || fd < 0) {
        if (f)
            fileclose(f);
        iunlock(ip);
        iput(ip);
        end_op();
        return (uint64_t)-1;
    }

    f->type = FD_INODE;
    f->ip = ip;
    f->off = 0;
    f->readable = !(flags & O_WRONLY);
    f->writable = (flags & O_WRONLY) || (flags & O_RDWR);

    iunlock(ip); /* keep the ref; the file holds it now */
    end_op();
    return (uint64_t)fd;
}

/* exit(code): close the process's open files, then retire it. */
static uint64_t sys_exit(void)
{
    int code = (int)arg_raw(0);
    kprintf("fstest: exit(%d)\n", code);

    for (int fd = 0; fd < NOFILE; fd++) {
        if (myproc()->ofile[fd]) {
            fileclose(myproc()->ofile[fd]);
            myproc()->ofile[fd] = 0;
        }
    }
    myproc()->state = DEAD;
    return 0;
}

/* Decode the pending ecall: number in a7, args in a0..a5, result back in a0. */
void syscall(void)
{
    struct trapframe *tf = myproc()->trapframe;
    uint64_t num = tf->a7;

    switch (num) {
    case SYS_write:
        tf->a0 = sys_write();
        break;
    case SYS_read:
        tf->a0 = sys_read();
        break;
    case SYS_open:
        tf->a0 = sys_open();
        break;
    case SYS_close:
        tf->a0 = sys_close();
        break;
    case SYS_exit:
        tf->a0 = sys_exit();
        break;
    default:
        kprintf("syscall: unknown number %lu\n", num);
        tf->a0 = (uint64_t)-1;
        break;
    }
}
