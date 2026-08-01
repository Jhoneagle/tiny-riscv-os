#include "uart.h"

void kernel_main(void)
{
    uart_puts("\n");
    uart_puts("tiny-riscv-os: hello from S-mode!\n");
    uart_puts("M0 boot OK -- halting in a wfi loop.\n");

    for (;;)
        __asm__ volatile("wfi");
}
