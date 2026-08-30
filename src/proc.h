#ifndef PROC_H
#define PROC_H

#include <stdint.h>

#include "file.h"
#include "vm.h"

/* Callee-saved registers a thread must preserve across swtch. The field order
 * here must match the offsets in swtch.S. */
struct context {
    uint64_t ra;
    uint64_t sp;
    uint64_t s0, s1, s2, s3, s4, s5;
    uint64_t s6, s7, s8, s9, s10, s11;
};

/* Saved user register state across a U->S trap. uservec/userret (trap.S) load
 * and store these by byte offset, so the field ORDER AND SIZE here are load-
 * bearing — do not reorder without updating trap.S. */
struct trapframe {
    /*   0 */ uint64_t kernel_sp; /* top of this process's kernel stack */
    /*   8 */ uint64_t epc;       /* saved user pc (sepc) */
    /*  16 */ uint64_t ra;
    /*  24 */ uint64_t sp;        /* user sp */
    /*  32 */ uint64_t gp;
    /*  40 */ uint64_t tp;
    /*  48 */ uint64_t t0;
    /*  56 */ uint64_t t1;
    /*  64 */ uint64_t t2;
    /*  72 */ uint64_t s0;
    /*  80 */ uint64_t s1;
    /*  88 */ uint64_t a0;
    /*  96 */ uint64_t a1;
    /* 104 */ uint64_t a2;
    /* 112 */ uint64_t a3;
    /* 120 */ uint64_t a4;
    /* 128 */ uint64_t a5;
    /* 136 */ uint64_t a6;
    /* 144 */ uint64_t a7;
    /* 152 */ uint64_t s2;
    /* 160 */ uint64_t s3;
    /* 168 */ uint64_t s4;
    /* 176 */ uint64_t s5;
    /* 184 */ uint64_t s6;
    /* 192 */ uint64_t s7;
    /* 200 */ uint64_t s8;
    /* 208 */ uint64_t s9;
    /* 216 */ uint64_t s10;
    /* 224 */ uint64_t s11;
    /* 232 */ uint64_t t3;
    /* 240 */ uint64_t t4;
    /* 248 */ uint64_t t5;
    /* 256 */ uint64_t t6;
    /* 264 */ uint64_t kernel_hartid; /* this hart's id; uservec reloads it into tp */
};

enum procstate { UNUSED, EMBRYO, RUNNABLE, RUNNING, SLEEPING, DEAD };

struct proc {
    struct context context;      /* saved registers for swtch */
    char *stack;                 /* bottom of this thread's kernel stack */
    enum procstate state;
    void *chan;                  /* if SLEEPING, the wait channel we sleep on */
    int id;
    const char *name;
    void (*fn)(void);            /* kernel-thread entry (0 for a user process) */
    struct trapframe *trapframe; /* user register save area (0 for a kernel thread) */
    struct file *ofile[NOFILE];  /* open files, indexed by file descriptor */
};

/* Maximum harts we support. QEMU is booted with -smp NCPU. */
#define NCPU 4

/* Per-hart state. Each hart runs its own scheduler loop on its own stack; `proc`
 * is the proc it is currently running (0 while in the scheduler), and `context`
 * is the scheduler's own saved registers for swtch. noff/intena implement the
 * nested interrupt-disable used by push_off/pop_off. */
struct cpu {
    struct proc *proc;      /* the proc running on this hart, or 0 */
    struct context context; /* this hart's scheduler context */
    int noff;               /* depth of push_off nesting */
    int intena;             /* interrupt-enable state before the first push_off */
};

extern struct cpu cpus[NCPU];

int cpuid(void);            /* this hart's id (read from tp) */
struct cpu *mycpu(void);    /* this hart's cpu struct */
struct proc *myproc(void);  /* the proc running on this hart (0 in the scheduler) */

void procinit(void);        /* init the process-table lock */
struct proc *thread_create(void (*fn)(void), const char *name);
struct proc *userinit(void); /* create the first user process; returns it (0 on fail) */
void scheduler(void); /* per-hart round-robin; idles with interrupts on, never returns */
void yield(void);     /* give up the CPU (cooperative or from the timer) */

/* Block the current proc on `chan`, atomically releasing `lk` while asleep and
 * reacquiring it before returning. `lk` is the spinlock protecting the condition
 * being waited on. */
struct spinlock;
void sleep(void *chan, struct spinlock *lk);
void wakeup(void *chan); /* wake every proc sleeping on `chan` */

#endif /* PROC_H */
