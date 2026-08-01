#ifndef VM_H
#define VM_H

#include <stdint.h>

typedef uint64_t pte_t;
typedef uint64_t *pagetable_t;

extern pagetable_t kernel_pagetable;

void kvminit(void);     /* build the kernel page table */
void kvminithart(void); /* load satp and enable paging on this hart */

int mappages(pagetable_t pt, uint64_t va, uint64_t size, uint64_t pa, int perm);
pte_t *walk(pagetable_t pt, uint64_t va, int alloc);

/* Print the three-level page-table walk for one VA (debug aid). */
void vmprint_walk(pagetable_t pt, uint64_t va);

#endif /* VM_H */
