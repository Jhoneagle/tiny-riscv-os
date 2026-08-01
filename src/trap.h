#ifndef TRAP_H
#define TRAP_H

void trap_init(void);  /* install the S-mode trap vector */
void timer_init(void); /* arm the timer and enable interrupts */

#endif /* TRAP_H */
