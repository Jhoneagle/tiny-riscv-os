#include <stdint.h>

#include "printf.h"
#include "proc.h"
#include "syscall.h"
#include "uart.h"
#include "vm.h"

/* sys_write(fd, buf, len): write len bytes of a user buffer to the console.
 * Only fd 1 (stdout) and 2 (stderr) are backed. The user pointer is never
 * dereferenced directly — copyin validates and bounces it through a kernel
 * buffer, so a bogus pointer returns -1 instead of faulting the kernel. */
static uint64_t sys_write(void)
{
    struct trapframe *tf = current->trapframe;
    int fd = (int)tf->a0;
    uint64_t uaddr = tf->a1;
    uint64_t len = tf->a2;

    if (fd != 1 && fd != 2)
        return (uint64_t)-1;

    char buf[128];
    uint64_t written = 0;
    while (written < len) {
        uint64_t chunk = len - written;
        if (chunk > sizeof(buf))
            chunk = sizeof(buf);

        if (copyin(kernel_pagetable, buf, uaddr + written, chunk) < 0) {
            kprintf("sys_write: rejected bad user pointer %p\n",
                    (void *)(uaddr + written));
            return (uint64_t)-1;
        }

        for (uint64_t i = 0; i < chunk; i++)
            uart_putc(buf[i]);
        written += chunk;
    }
    return written;
}

/* sys_exit(code): retire the calling process. usertrap sees the DEAD state and
 * switches to the scheduler, which never reschedules it; other procs run on. */
static uint64_t sys_exit(void)
{
    int code = (int)current->trapframe->a0;
    kprintf("initcode: exit(%d)\n", code);
    current->state = DEAD;
    return 0;
}

/* Decode the pending ecall: number in a7, args in a0..a5, result back in a0. */
void syscall(void)
{
    struct trapframe *tf = current->trapframe;
    uint64_t num = tf->a7;

    switch (num) {
    case SYS_write:
        tf->a0 = sys_write();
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
