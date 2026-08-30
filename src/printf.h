#ifndef PRINTF_H
#define PRINTF_H

/* Tiny freestanding printf over the UART.
 * Supports %c %s %d %u %x %p and the l length modifier (%ld/%lu/%lx). */
void printfinit(void); /* init the console lock (call before other harts start) */
void kprintf(const char *fmt, ...);

#endif /* PRINTF_H */
