#ifndef SBI_H
#define SBI_H

#include <stdint.h>

/* SBI TIME extension: schedule the next S-mode timer interrupt at an
 * absolute time value. Also clears any pending timer interrupt. */
void sbi_set_timer(uint64_t stime_value);

/* SBI IPI extension: raise a supervisor software interrupt on the selected
 * harts (bit i of hart_mask => hart hart_mask_base + i). */
void sbi_send_ipi(uint64_t hart_mask, uint64_t hart_mask_base);

/* SBI HSM extension: start a stopped secondary hart at start_addr (S-mode, a0 =
 * hartid, a1 = opaque, paging off). Returns the SBI error code (0 on success). */
long sbi_hart_start(uint64_t hartid, uint64_t start_addr, uint64_t opaque);

/* SBI legacy shutdown: power the machine off (QEMU exits). Never returns. */
void sbi_shutdown(void);

#endif /* SBI_H */
