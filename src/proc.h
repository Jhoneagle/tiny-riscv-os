#ifndef PROC_H
#define PROC_H

#include <stdint.h>

/* Callee-saved registers a thread must preserve across swtch. The field order
 * here must match the offsets in swtch.S. */
struct context {
    uint64_t ra;
    uint64_t sp;
    uint64_t s0, s1, s2, s3, s4, s5;
    uint64_t s6, s7, s8, s9, s10, s11;
};

enum procstate { UNUSED, RUNNABLE, RUNNING, DEAD };

struct proc {
    struct context context; /* saved registers for swtch */
    char *stack;            /* bottom of this thread's kernel stack */
    enum procstate state;
    int id;
    const char *name;
    void (*fn)(void); /* thread entry function */
};

extern struct proc *current; /* the thread running now (0 in the scheduler) */

struct proc *thread_create(void (*fn)(void), const char *name);
void scheduler(void); /* never returns */
void yield(void);     /* give up the CPU (cooperative or from the timer) */

#endif /* PROC_H */
