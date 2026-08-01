#ifndef PRINTF_H
#define PRINTF_H

/* Tiny freestanding printf over the UART.
 * Supports %c %s %d %u %x %p and the l length modifier (%ld/%lu/%lx). */
void kprintf(const char *fmt, ...);

#endif /* PRINTF_H */
