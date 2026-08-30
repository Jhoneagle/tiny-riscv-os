/* PLIC driver for the QEMU `virt` machine. The PLIC has a separate "context" per
 * hart per privilege level; the enable/threshold/claim registers below are
 * indexed by hart so each hart talks to its own S-mode context. Every hart
 * enables the virtio sources, so the disk's completion interrupt can be serviced
 * by whichever hart the PLIC delivers it to (the boot hart is chosen by lottery,
 * so we must not pin device IRQs to hart 0). The PLIC hands the claim to exactly
 * one hart; any other hart that races sees claim 0 and does nothing. The 8
 * virtio-mmio slots use IRQs 1..8; we enable all since the disk lands in one. */

#include <stdint.h>

#include "memlayout.h"
#include "plic.h"
#include "proc.h"
#include "riscv.h"

/* Per-hart S-mode context register addresses (matching the xv6 layout). */
#define PLIC_PRIORITY(irq)  ((volatile uint32_t *)(PLIC + (irq) * 4))
#define PLIC_SENABLE(hart)  ((volatile uint32_t *)(PLIC + 0x2080 + (hart) * 0x100))
#define PLIC_STHRESHOLD(h)  ((volatile uint32_t *)(PLIC + 0x201000 + (h) * 0x2000))
#define PLIC_SCLAIM(hart)   ((volatile uint32_t *)(PLIC + 0x201004 + (hart) * 0x2000))

#define VIRTIO_IRQ_BITS 0x1fe /* bits 1..8 -> the 8 virtio-mmio slots */

void plicinit(void)
{
    for (int irq = 1; irq <= 8; irq++)
        *PLIC_PRIORITY(irq) = 1; /* any nonzero priority enables the source */
}

void plicinithart(void)
{
    int hart = cpuid();
    *PLIC_SENABLE(hart) = VIRTIO_IRQ_BITS; /* let the disk IRQ reach this hart */
    *PLIC_STHRESHOLD(hart) = 0;            /* accept any priority > 0 */
    w_sie(r_sie() | SIE_SEIE);             /* enable S-mode external interrupts */
}

int plic_claim(void)
{
    return (int)*PLIC_SCLAIM(cpuid());
}

void plic_complete(int irq)
{
    *PLIC_SCLAIM(cpuid()) = (uint32_t)irq;
}
