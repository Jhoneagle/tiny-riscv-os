#ifndef SBI_H
#define SBI_H

#include <stdint.h>

/* SBI TIME extension: schedule the next S-mode timer interrupt at an
 * absolute time value. Also clears any pending timer interrupt. */
void sbi_set_timer(uint64_t stime_value);

/* SBI legacy shutdown: power the machine off (QEMU exits). Never returns. */
void sbi_shutdown(void);

#endif /* SBI_H */
