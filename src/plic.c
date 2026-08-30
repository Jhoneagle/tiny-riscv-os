/* PLIC driver for the QEMU `virt` machine. We only ever run on hart 0, so the
 * context registers below are hardcoded to hart 0's S-mode context. The 8
 * virtio-mmio slots use IRQs 1..8; we enable all of them since the disk lands
 * in one of them. */

#include <stdint.h>

#include "memlayout.h"
#include "plic.h"
#include "riscv.h"

/* Register addresses (hart 0's S-mode context), matching the xv6 layout. */
#define PLIC_PRIORITY(irq) ((volatile uint32_t *)(PLIC + (irq) * 4))
#define PLIC_SENABLE       ((volatile uint32_t *)(PLIC + 0x2080))
#define PLIC_STHRESHOLD    ((volatile uint32_t *)(PLIC + 0x201000))
#define PLIC_SCLAIM        ((volatile uint32_t *)(PLIC + 0x201004))

#define VIRTIO_IRQ_BITS 0x1fe /* bits 1..8 -> the 8 virtio-mmio slots */

void plicinit(void)
{
    for (int irq = 1; irq <= 8; irq++)
        *PLIC_PRIORITY(irq) = 1; /* any nonzero priority enables the source */
}

void plicinithart(void)
{
    *PLIC_SENABLE = VIRTIO_IRQ_BITS; /* let these IRQs reach hart 0 S-mode */
    *PLIC_STHRESHOLD = 0;            /* accept any priority > 0 */
    w_sie(r_sie() | SIE_SEIE);       /* enable S-mode external interrupts */
}

int plic_claim(void)
{
    return (int)*PLIC_SCLAIM;
}

void plic_complete(int irq)
{
    *PLIC_SCLAIM = (uint32_t)irq;
}
