#ifndef TRAP_H
#define TRAP_H

void trap_init(void);   /* install the S-mode trap vector */
void timer_init(void);  /* arm the timer and enable interrupts */
void usertrap(void);    /* C half of the user trap path (called from uservec) */
void usertrapret(void); /* return to U-mode (also a user proc's first entry) */

#endif /* TRAP_H */
