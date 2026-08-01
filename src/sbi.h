#ifndef SBI_H
#define SBI_H

#include <stdint.h>

/* SBI TIME extension: schedule the next S-mode timer interrupt at an
 * absolute time value. Also clears any pending timer interrupt. */
void sbi_set_timer(uint64_t stime_value);

#endif /* SBI_H */
