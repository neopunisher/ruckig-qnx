/*
 * setpoint_follow - an example consumer of rt_ruckig's setpoint: maps every
 * joint to a hobby-servo pulse width (500..2500 us over the joint's range),
 * the way a PWM servo driver (e.g. on a Raspberry Pi 5 under QNX) would.
 * It polls the shared memory at --hz and prints one line per --print-ms.
 *
 * usage: setpoint_follow [--hz 50] [--print-ms 200] [--count N]
 * Copyright (c) 2026 Carter Cole. MIT License.
 */
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include "setpoint.h"

int main(int argc, char **argv)
{
    double hz = 50;
    int print_ms = 200, count = -1;
    static struct option opts[] = {{"hz", 1, 0, 'z'}, {"print-ms", 1, 0, 'p'}, {"count", 1, 0, 'n'}, {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "", opts, NULL)) != -1) {
        switch (c) {
        case 'z': hz = atof(optarg); break;
        case 'p': print_ms = atoi(optarg); break;
        case 'n': count = atoi(optarg); break;
        default: fprintf(stderr, "usage: setpoint_follow [--hz H] [--print-ms M] [--count N]\n"); return 2;
        }
    }
    int fd = shm_open(RUCKIG_SHM_NAME, O_RDONLY, 0);
    if (fd == -1) {
        perror("shm_open " RUCKIG_SHM_NAME " (is rt_ruckig running?)");
        return 1;
    }
    const struct ruckig_setpoint *sp = mmap(NULL, sizeof *sp, PROT_READ, MAP_SHARED, fd, 0);
    if (sp == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    long every = (long)(print_ms * hz / 1000.0);
    if (every < 1)
        every = 1;
    for (long k = 0; count < 0 || k < (long)count * every; k++) {
        struct ruckig_setpoint s;
        if (sp->magic == RUCKIG_SETPOINT_MAGIC && ruckig_setpoint_read(sp, &s, 100) == 0 && k % every == 0) {
            printf("cycle %8llu  servo us:", (unsigned long long)s.cycle);
            for (uint32_t j = 0; j < s.dofs && j < RUCKIG_MAX_DOFS; j++) {
                double u = (s.position[j] - s.min_position[j]) / (s.max_position[j] - s.min_position[j]);
                printf(" %5.0f", 500.0 + 2000.0 * u);
            }
            printf("%s\n", (s.flags & RUCKIG_SP_RUNNING) ? "" : "  (producer stopped)");
            fflush(stdout);
        }
        usleep((useconds_t)(1e6 / hz));
    }
    return 0;
}
