#ifndef MEMLAYOUT_H
#define MEMLAYOUT_H

/* QEMU virt physical memory map (the pieces M2 needs). */

#define UART0      0x10000000UL /* NS16550 UART registers */
#define VIRTIO0    0x10001000UL /* base of the 8 virtio-mmio slots */
#define VIRTIO0_SIZE 0x00008000UL /* 8 slots * 4 KiB (the disk is in one of them) */
#define PLIC       0x0c000000UL /* platform-level interrupt controller */
#define PLIC_SIZE  0x00400000UL
#define CLINT      0x02000000UL /* core-local interruptor */
#define CLINT_SIZE 0x00010000UL

#define KERNBASE 0x80200000UL /* kernel load / link address (S-mode entry) */
#define PHYSTOP  0x88000000UL /* top of RAM: 128 MiB above 0x80000000 */

/* User address space. Page 0 is deliberately left unmapped as a null-pointer
 * guard; the user program is loaded at USER_TEXT (as many pages as it needs),
 * and its one-page stack sits at USER_STACK, well above any reasonable program. */
#define USER_TEXT  0x1000UL  /* user program loaded / entered here */
#define USER_STACK 0x8000UL  /* base of the one-page user stack */

#endif /* MEMLAYOUT_H */
