#ifndef MEMLAYOUT_H
#define MEMLAYOUT_H

/* QEMU virt physical memory map (the pieces M2 needs). */

#define UART0      0x10000000UL /* NS16550 UART registers */
#define CLINT      0x02000000UL /* core-local interruptor */
#define CLINT_SIZE 0x00010000UL

#define KERNBASE 0x80200000UL /* kernel load / link address (S-mode entry) */
#define PHYSTOP  0x88000000UL /* top of RAM: 128 MiB above 0x80000000 */

#endif /* MEMLAYOUT_H */
