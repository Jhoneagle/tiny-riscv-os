/* NS16550A UART on QEMU `virt`, memory-mapped at 0x10000000. */
#include <stdint.h>
#include "uart.h"

#define UART0 0x10000000UL

/* Register offsets we need for polled output. */
#define UART_THR (*(volatile uint8_t *)(UART0 + 0)) /* transmit holding reg */
#define UART_LSR (*(volatile uint8_t *)(UART0 + 5)) /* line status reg */
#define UART_LSR_THRE 0x20                          /* THR empty bit */

void uart_putc(char c)
{
    while ((UART_LSR & UART_LSR_THRE) == 0)
        ;
    UART_THR = (uint8_t)c;
}

void uart_puts(const char *s)
{
    for (; *s != '\0'; s++) {
        if (*s == '\n')
            uart_putc('\r');
        uart_putc(*s);
    }
}
