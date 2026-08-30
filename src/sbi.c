#include "sbi.h"

#define SBI_EXT_TIME     0x54494D45UL /* "TIME" extension id */
#define SBI_TIME_SET     0            /* function id: set_timer */
#define SBI_EXT_IPI      0x735049UL   /* "IPI" extension id */
#define SBI_IPI_SEND     0            /* function id: send_ipi */
#define SBI_EXT_HSM      0x48534DUL   /* "HSM" extension id */
#define SBI_HSM_START    0            /* function id: hart_start */
#define SBI_LEGACY_SHUTDOWN 0x08UL    /* legacy extension: system shutdown */

void sbi_set_timer(uint64_t stime_value)
{
    register uint64_t a0 __asm__("a0") = stime_value;
    register uint64_t a6 __asm__("a6") = SBI_TIME_SET;
    register uint64_t a7 __asm__("a7") = SBI_EXT_TIME;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a6), "r"(a7) : "memory");
}

/* Send a supervisor software interrupt (IPI) to the harts selected by
 * hart_mask (bit i => hart hart_mask_base + i). */
void sbi_send_ipi(uint64_t hart_mask, uint64_t hart_mask_base)
{
    register uint64_t a0 __asm__("a0") = hart_mask;
    register uint64_t a1 __asm__("a1") = hart_mask_base;
    register uint64_t a6 __asm__("a6") = SBI_IPI_SEND;
    register uint64_t a7 __asm__("a7") = SBI_EXT_IPI;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a6), "r"(a7) : "memory");
}

/* Bring a stopped secondary hart online: it will begin executing in S-mode at
 * start_addr with a0 = hartid and a1 = opaque, paging off. Returns the SBI
 * error code (0 == success). */
long sbi_hart_start(uint64_t hartid, uint64_t start_addr, uint64_t opaque)
{
    register uint64_t a0 __asm__("a0") = hartid;
    register uint64_t a1 __asm__("a1") = start_addr;
    register uint64_t a2 __asm__("a2") = opaque;
    register uint64_t a6 __asm__("a6") = SBI_HSM_START;
    register uint64_t a7 __asm__("a7") = SBI_EXT_HSM;
    __asm__ volatile("ecall"
                     : "+r"(a0), "+r"(a1)
                     : "r"(a2), "r"(a6), "r"(a7)
                     : "memory");
    return (long)a0; /* SBI error code */
}

void sbi_shutdown(void)
{
    register uint64_t a7 __asm__("a7") = SBI_LEGACY_SHUTDOWN;
    __asm__ volatile("ecall" : : "r"(a7) : "memory");
    for (;;) /* SBI does not return, but keep the compiler happy */
        __asm__ volatile("wfi");
}
