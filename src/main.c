#include "printf.h"
#include "trap.h"
#include "uart.h"

void kernel_main(void)
{
    uart_puts("\n");
    uart_puts("tiny-riscv-os: hello from S-mode!\n");

    trap_init();
    timer_init();

    kprintf("M1: trap vector installed, timer armed -- ticks follow.\n");

    for (;;)
        __asm__ volatile("wfi");
}
