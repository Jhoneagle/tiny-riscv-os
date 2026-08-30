#ifndef PLIC_H
#define PLIC_H

/* Platform-Level Interrupt Controller: routes device IRQs (e.g. virtio-blk
 * completion) to a hart's S-mode external-interrupt line. */
void plicinit(void);     /* set IRQ priorities (global, once) */
void plicinithart(void); /* enable IRQs + threshold for this hart; arm sie.SEIE */
int plic_claim(void);    /* which IRQ is pending (0 = none) */
void plic_complete(int irq); /* tell the PLIC the IRQ has been serviced */

#endif /* PLIC_H */
