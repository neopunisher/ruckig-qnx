/*
 * setpoint.h - the setpoint that rt_ruckig publishes every cycle, for other
 * processes (a servo/PWM driver, a logger, a UI) to consume.
 *
 * Two ways to get it on QNX:
 *   1. Shared memory  /dev/shmem/ruckig_setpoint  (shm_open(RUCKIG_SHM_NAME)):
 *      zero-copy, lock-free, for real-time consumers. Read it with
 *      ruckig_setpoint_read() below (a seqlock: never blocks the writer).
 *   2. Resource manager  /dev/ruckig  : `cat /dev/ruckig` prints the same data as
 *      text; `echo "0.5 -0.2 1 0 0 0" > /dev/ruckig` commands a new target.
 *
 * Plain C11, no Ruckig or C++ needed on the consumer side.
 * Copyright (c) 2026 Carter Cole. MIT License.
 */
#ifndef RUCKIG_QNX_SETPOINT_H
#define RUCKIG_QNX_SETPOINT_H
#include <stdint.h>
#include <string.h>

#define RUCKIG_SHM_NAME "/ruckig_setpoint"
#define RUCKIG_SETPOINT_MAGIC 0x31474b52u /* "RKG1" */
#define RUCKIG_MAX_DOFS 8

#define RUCKIG_SP_NEW_CALC 0x1u /* Ruckig computed a new trajectory this cycle */
#define RUCKIG_SP_REACHED 0x2u  /* the current target has been reached */
#define RUCKIG_SP_RUNNING 0x4u  /* the producer's loop is running */

struct ruckig_setpoint {
    uint32_t magic;      /* RUCKIG_SETPOINT_MAGIC once initialised */
    uint32_t seq;        /* seqlock: odd while the writer is updating */
    uint32_t dofs;       /* number of joints in use (<= RUCKIG_MAX_DOFS) */
    uint32_t flags;      /* RUCKIG_SP_* */
    uint64_t cycle;      /* control cycle counter */
    uint64_t release_ns; /* CLOCK_MONOTONIC time this cycle was released */
    uint32_t period_ns;  /* control period */
    uint32_t pad;
    double position[RUCKIG_MAX_DOFS];     /* rad, the setpoint to command now */
    double velocity[RUCKIG_MAX_DOFS];     /* rad/s */
    double acceleration[RUCKIG_MAX_DOFS]; /* rad/s^2 */
    double target[RUCKIG_MAX_DOFS];       /* rad, where the trajectory is heading */
    double min_position[RUCKIG_MAX_DOFS]; /* joint range, for mapping to e.g. servo pulse widths */
    double max_position[RUCKIG_MAX_DOFS];
};

/* writer side (one writer only) */
static inline void ruckig_setpoint_begin(struct ruckig_setpoint *sp)
{
    __atomic_store_n(&sp->seq, sp->seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
}
static inline void ruckig_setpoint_end(struct ruckig_setpoint *sp)
{
    __atomic_store_n(&sp->seq, sp->seq + 1, __ATOMIC_RELEASE);
}

/* reader side: copies a consistent snapshot into *out; returns 0, or -1 if the
 * writer kept it busy for `tries` attempts (it updates for well under 1 us). */
static inline int ruckig_setpoint_read(const struct ruckig_setpoint *sp, struct ruckig_setpoint *out, int tries)
{
    while (tries-- > 0) {
        uint32_t s1 = __atomic_load_n(&sp->seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u)
            continue;
        memcpy(out, (const void *)sp, sizeof *out);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&sp->seq, __ATOMIC_RELAXED) == s1)
            return 0;
    }
    return -1;
}
#endif
