#include "sbi.h"

#define SBI_EXT_TIME 0x54494D45UL /* "TIME" extension id */
#define SBI_TIME_SET 0            /* function id: set_timer */

void sbi_set_timer(uint64_t stime_value)
{
    register uint64_t a0 __asm__("a0") = stime_value;
    register uint64_t a6 __asm__("a6") = SBI_TIME_SET;
    register uint64_t a7 __asm__("a7") = SBI_EXT_TIME;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a6), "r"(a7) : "memory");
}
