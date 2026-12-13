/*
 * cpu_hog - background CPU load for the rt_ruckig isolation test: busy for
 * --busy-ms, idle for --idle-ms, at a given priority, pinned to one CPU
 * (like a periodic logger/compressor sharing the control core).
 *
 * usage: cpu_hog [--prio 20] [--cpu 0] [--busy-ms 5] [--idle-ms 5] [--duration-s 30]
 * QNX APIs: ThreadCtl(_NTO_TCTL_RUNMASK), ClockCycles, SYSPAGE_ENTRY(qtime).
 * Copyright (c) 2026 Carter Cole. MIT License.
 */
#include <getopt.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

int main(int argc, char **argv)
{
    int prio = 20, cpu = 0;
    double busy_ms = 5, idle_ms = 5, duration_s = 30;
    static struct option opts[] = {{"prio", 1, 0, 'p'}, {"cpu", 1, 0, 'c'}, {"busy-ms", 1, 0, 'b'},
                                   {"idle-ms", 1, 0, 'i'}, {"duration-s", 1, 0, 'd'}, {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "", opts, NULL)) != -1) {
        switch (c) {
        case 'p': prio = atoi(optarg); break;
        case 'c': cpu = atoi(optarg); break;
        case 'b': busy_ms = atof(optarg); break;
        case 'i': idle_ms = atof(optarg); break;
        case 'd': duration_s = atof(optarg); break;
        default: fprintf(stderr, "usage: cpu_hog [--prio P] [--cpu C] [--busy-ms B] [--idle-ms I] [--duration-s S]\n"); return 2;
        }
    }
    struct sched_param sp = {.sched_priority = prio};
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (err)
        fprintf(stderr, "cpu_hog: SCHED_FIFO/%d: %s\n", prio, strerror(err));
    if (cpu >= 0 && ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << cpu)) == -1)
        perror("cpu_hog: ThreadCtl(_NTO_TCTL_RUNMASK)");
    uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    uint64_t busy = (uint64_t)(busy_ms * 1e-3 * (double)cps);
    uint64_t end = ClockCycles() + (uint64_t)(duration_s * (double)cps);
    fprintf(stderr, "cpu_hog: prio %d FIFO, cpu %d, busy %.1f ms / idle %.1f ms for %.0f s\n", prio, cpu, busy_ms, idle_ms,
            duration_s);
    volatile uint64_t sink = 0;
    while (ClockCycles() < end) {
        uint64_t t0 = ClockCycles();
        while (ClockCycles() - t0 < busy)
            sink++;
        if (idle_ms > 0)
            usleep((useconds_t)(idle_ms * 1000));
    }
    return 0;
}
