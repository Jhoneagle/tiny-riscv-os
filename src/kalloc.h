#ifndef KALLOC_H
#define KALLOC_H

void kinit(void);      /* build the free list from kernel end to PHYSTOP */
void *kalloc(void);    /* return one zeroed 4 KiB page, or 0 if none free */
void kfree(void *pa);  /* return a page to the free list */

#endif /* KALLOC_H */
