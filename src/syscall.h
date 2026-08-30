#ifndef SYSCALL_H
#define SYSCALL_H

/* Syscall numbers. The user program passes one of these in a7 before `ecall`.
 * Shared between the kernel dispatcher (syscall.c) and the user program
 * (user/initcode.S), so this header must stay assembler-clean. */
#define SYS_write 1
#define SYS_exit  2
#define SYS_open  3
#define SYS_read  4
#define SYS_close 5

#ifndef __ASSEMBLER__
void syscall(void); /* dispatch the current process's pending ecall */
#endif

#endif /* SYSCALL_H */
