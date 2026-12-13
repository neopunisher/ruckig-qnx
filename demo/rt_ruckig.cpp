/*
 * rt_ruckig - a 1 kHz hard-real-time Ruckig control loop for QNX 8.0.
 *
 * Every cycle it calls Ruckig's online trajectory generator for a 6-joint arm
 * and publishes the new setpoint. Targets change while the arm is moving, so
 * Ruckig re-plans from the current (moving) state, jerk-limited, inside the
 * 1 ms cycle. It measures every cycle and prints min/avg/p99/p99.9/max for the
 * Ruckig compute time, release latency, period jitter and response time, plus
 * deadline misses, and writes one CSV row per cycle.
 *
 * QNX APIs used:
 *   ChannelCreate / ConnectAttach / SIGEV_PULSE_INIT / TimerCreate /
 *   TimerSettime(TIMER_ABSTIME | TIMER_PRECISE) / MsgReceivePulse  release clock
 *   pthread_setschedparam(SCHED_FIFO)                               RT priority
 *   ThreadCtl(_NTO_TCTL_RUNMASK)                                    pin to a CPU
 *   ClockCycles + SYSPAGE_ENTRY(qtime)->cycles_per_sec               timing
 *   mlockall, shm_open + mmap (/dev/shmem/ruckig_setpoint)           setpoint output
 *   resource manager /dev/ruckig (devruckig.c)                       text view + commands
 *
 * usage: rt_ruckig [--duration-s 20] [--mode jump|track] [--retarget-s 2]
 *                  [--prio 60] [--cpu 0] [--period-us 1000] [--deadline-us 500]
 *                  [--csv out.csv] [--seed 42] [--quiet] [--no-dev]
 *
 * Copyright (c) 2026 Carter Cole. MIT License. Ruckig (c) Lars Berscheid, MIT.
 */
#include <ruckig/ruckig.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include <fcntl.h>
#include <getopt.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

#include "devruckig.h"
#include "setpoint.h"

using namespace ruckig;

constexpr size_t DOFS = 6;
constexpr int PULSE_RELEASE = _PULSE_CODE_MINAVAIL + 1;
/* Releases sit this far before the kernel tick they are served on (QNX timers
 * expire on clock ticks; see rtimer_init). It is a floor on release latency. */
constexpr uint64_t TICK_LEAD_NS = 50000;

static const char *JOINT[DOFS] = {"base", "shoulder", "elbow", "wrist1", "wrist2", "wrist3"};
/* a small 6-axis arm: big joints slower than the wrist (rad/s, rad/s^2, rad/s^3) */
static const double VMAX[DOFS] = {1.2, 1.0, 1.4, 2.0, 2.0, 2.6};
static const double AMAX[DOFS] = {4.0, 3.0, 4.0, 8.0, 8.0, 10.0};
static const double JMAX[DOFS] = {30.0, 25.0, 30.0, 60.0, 60.0, 80.0};
static const double PMIN[DOFS] = {-2.6, -1.6, -2.2, -2.6, -1.8, -3.0};
static const double PMAX[DOFS] = {2.6, 1.6, 2.2, 2.6, 1.8, 3.0};

static struct Config {
    double duration_s = 20.0;
    const char *mode = "jump";
    double retarget_s = 2.0;
    int prio = 60;
    int cpu = 0;
    uint64_t period_ns = 1000000;
    uint64_t deadline_ns = 500000;
    const char *csv = nullptr;
    unsigned seed = 42;
    bool quiet = false;
    bool dev = true;
} cfg;

struct Sample {
    uint64_t release_ns;   // ideal release, CLOCK_MONOTONIC
    uint32_t wake_ns;      // release -> running
    uint32_t interval_ns;  // this wake - previous wake (period jitter = |interval - period|)
    uint32_t compute_ns;   // Ruckig update() (ClockCycles)
    uint32_t response_ns;  // release -> setpoint published
    uint16_t flags;        // 1 new calculation, 2 miss, 4 skipped releases before this one, 8 external command
    uint16_t result;       // ruckig::Result + 100 (Working=100, Finished=101, errors <100)
    uint32_t skipped;      // releases that passed without running (the loop was blocked > 1 period)
    float pos[DOFS];
    float target[DOFS];
};

static std::atomic<int> stop_flag{0};
static std::vector<Sample> samples;
static std::atomic<size_t> n_samples{0};
static uint64_t cps; // ClockCycles per second
static uint64_t t_start_ns; // first release
static ruckig_setpoint *shm_sp;       // shared memory setpoint
static ruckig_setpoint local_sp;      // fallback if shm fails

/* single-slot mailbox for targets written to /dev/ruckig */
static struct {
    std::atomic<int> pending{0};
    double target[DOFS];
} mailbox;

static void on_signal(int) { stop_flag.store(1); }

static uint64_t now_ns()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

static uint32_t cyc_to_ns(uint64_t c) { return uint32_t(double(c) * 1e9 / double(cps)); }

/* ------------------------------------------------------------------ release timer */
struct RTimer {
    int chid = -1, coid = -1, id = -1;
    unsigned flags = 0;
    uint64_t next_ns = 0;
};

static int arm_at(RTimer &t, uint64_t when)
{
    _itimer it{};
    it.nsec = when;
    it.interval_nsec = 0;
    return TimerSettime(t.id, int(t.flags), &it, nullptr);
}

static int rtimer_init(RTimer &t, int prio)
{
    if ((t.chid = ChannelCreate(_NTO_CHF_PRIVATE)) == -1)
        return -1;
    if ((t.coid = ConnectAttach(0, 0, t.chid, _NTO_SIDE_CHANNEL, 0)) == -1)
        return -1;
    sigevent ev;
    SIGEV_PULSE_INIT(&ev, t.coid, prio, PULSE_RELEASE, 0);
    if ((t.id = TimerCreate(CLOCK_MONOTONIC, &ev)) == -1)
        return -1;
    t.flags = TIMER_ABSTIME | TIMER_PRECISE;
    if (arm_at(t, now_ns() + cfg.period_ns) == -1) {
        t.flags = TIMER_ABSTIME;
        if (arm_at(t, now_ns() + cfg.period_ns) == -1)
            return -1;
    }
    /* The first pulse arrives on a kernel tick. Put every later release
     * TICK_LEAD_NS before a tick so the phase between our releases and the
     * tick is fixed (otherwise it is an arbitrary 0..1 ms offset per run). */
    _pulse p;
    while (MsgReceivePulse(t.chid, &p, sizeof p, nullptr) == -1 && errno == EINTR) {
    }
    t.next_ns = now_ns() + 2 * cfg.period_ns - TICK_LEAD_NS;
    return arm_at(t, t.next_ns);
}

/* blocks until the next release; returns its ideal time, counts skipped releases */
static uint64_t rtimer_wait(RTimer &t, unsigned &skipped)
{
    _pulse p;
    for (;;) {
        if (MsgReceivePulse(t.chid, &p, sizeof p, nullptr) == -1) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (p.code == PULSE_RELEASE)
            break;
    }
    uint64_t now = now_ns();
    skipped = 0;
    while (t.next_ns + cfg.period_ns <= now) { // overran: drop missed releases, stay periodic
        t.next_ns += cfg.period_ns;
        skipped++;
    }
    uint64_t rel = t.next_ns;
    t.next_ns += cfg.period_ns;
    arm_at(t, t.next_ns);
    return rel;
}

/* ------------------------------------------------------------------ /dev/ruckig */
static int dev_format(char *buf, size_t len, void *)
{
    ruckig_setpoint s;
    if (ruckig_setpoint_read(shm_sp, &s, 1000) != 0)
        return snprintf(buf, len, "busy\n");
    int n = snprintf(buf, len, "cycle %" PRIu64 " period_us %u dofs %u%s%s\n", s.cycle, s.period_ns / 1000, s.dofs,
                     (s.flags & RUCKIG_SP_REACHED) ? " reached" : " moving",
                     (s.flags & RUCKIG_SP_RUNNING) ? "" : " stopped");
    n += snprintf(buf + n, len - n, "%-9s %9s %9s %9s %9s\n", "joint", "pos", "vel", "acc", "target");
    for (uint32_t i = 0; i < s.dofs && i < DOFS; i++)
        n += snprintf(buf + n, len - n, "%-9s %9.4f %9.4f %9.3f %9.4f\n", JOINT[i], s.position[i], s.velocity[i],
                      s.acceleration[i], s.target[i]);
    return n;
}

/* "home" or up to DOFS numbers (rad); missing joints keep the current target */
static int dev_command(const char *line, void *)
{
    if (mailbox.pending.load(std::memory_order_acquire))
        return EBUSY;
    ruckig_setpoint s;
    if (ruckig_setpoint_read(shm_sp, &s, 1000) != 0)
        return EBUSY;
    double t[DOFS];
    for (size_t i = 0; i < DOFS; i++)
        t[i] = s.target[i];
    while (*line == ' ' || *line == '\t')
        line++;
    if (strncmp(line, "home", 4) == 0) {
        for (size_t i = 0; i < DOFS; i++)
            t[i] = 0.0;
    } else {
        const char *p = line;
        size_t i = 0;
        for (; i < DOFS; i++) {
            char *end;
            double v = strtod(p, &end);
            if (end == p)
                break;
            t[i] = std::clamp(v, PMIN[i], PMAX[i]);
            p = end;
        }
        if (i == 0)
            return EINVAL;
    }
    for (size_t i = 0; i < DOFS; i++)
        mailbox.target[i] = t[i];
    mailbox.pending.store(1, std::memory_order_release);
    return EOK;
}

/* ------------------------------------------------------------------ stats */
struct Stat {
    double min, avg, p50, p99, p999, max;
};

static Stat stats_of(std::vector<double> v)
{
    Stat s{};
    if (v.empty())
        return s;
    std::sort(v.begin(), v.end());
    double sum = 0;
    for (double x : v)
        sum += x;
    auto pct = [&](double p) { return v[std::min(v.size() - 1, size_t(p * double(v.size() - 1) + 0.5))]; };
    s.min = v.front();
    s.avg = sum / double(v.size());
    s.p50 = pct(0.50);
    s.p99 = pct(0.99);
    s.p999 = pct(0.999);
    s.max = v.back();
    return s;
}

static void print_stat(const char *name, const Stat &s)
{
    printf("  %-26s %8.2f %8.2f %8.2f %8.2f %8.2f %8.2f\n", name, s.min, s.avg, s.p50, s.p99, s.p999, s.max);
}

/* live one-line-per-second view, from a low-priority thread */
static void *reporter(void *)
{
    pthread_setname_np(pthread_self(), "reporter");
    size_t last = 0;
    while (!stop_flag.load()) {
        usleep(1000000);
        size_t n = n_samples.load(std::memory_order_acquire);
        if (n <= last)
            continue;
        double cmax = 0, csum = 0, jmax = 0;
        unsigned miss = 0, calc = 0;
        for (size_t i = last; i < n; i++) {
            const Sample &s = samples[i];
            csum += s.compute_ns;
            cmax = std::max(cmax, double(s.compute_ns));
            if (i > 0)
                jmax = std::max(jmax, std::fabs(double(s.interval_ns) - double(cfg.period_ns)));
            miss += ((s.flags & 2) != 0) + s.skipped;
            calc += (s.flags & 1) != 0;
        }
        const Sample &cur = samples[n - 1];
        char bars[DOFS * 12 + 1];
        char *b = bars;
        for (size_t j = 0; j < DOFS; j++) { // one 7-char bar per joint, # marks the position in its range
            int k = int(std::lround((cur.pos[j] - PMIN[j]) / (PMAX[j] - PMIN[j]) * 6.0));
            k = std::clamp(k, 0, 6);
            *b++ = '[';
            for (int c = 0; c < 7; c++)
                *b++ = c == k ? '#' : (c == 3 ? '|' : '-');
            *b++ = ']';
            *b++ = ' ';
        }
        *b = '\0';
        printf("t=%3.0fs  ruckig avg %5.2f max %6.2f us  new traj %3u  jitter max %7.2f us  miss %4u  %s\n",
               double(cur.release_ns - t_start_ns) * 1e-9 + 0.0005, csum / double(n - last) / 1000.0, cmax / 1000.0,
               calc, jmax / 1000.0, miss, bars);
        fflush(stdout);
        last = n;
    }
    return nullptr;
}

static void usage()
{
    fprintf(stderr,
            "usage: rt_ruckig [--duration-s S] [--mode jump|track] [--retarget-s S] [--prio P] [--cpu C|-1]\n"
            "                 [--period-us U] [--deadline-us U] [--csv FILE] [--seed N] [--quiet] [--no-dev]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    static option opts[] = {{"duration-s", 1, 0, 'd'}, {"mode", 1, 0, 'm'},     {"retarget-s", 1, 0, 'r'},
                            {"prio", 1, 0, 'p'},       {"cpu", 1, 0, 'c'},      {"period-us", 1, 0, 'T'},
                            {"deadline-us", 1, 0, 'D'}, {"csv", 1, 0, 'o'},      {"seed", 1, 0, 's'},
                            {"quiet", 0, 0, 'q'},      {"no-dev", 0, 0, 'n'},   {"help", 0, 0, 'h'},
                            {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "", opts, nullptr)) != -1) {
        switch (c) {
        case 'd': cfg.duration_s = atof(optarg); break;
        case 'm': cfg.mode = optarg; break;
        case 'r': cfg.retarget_s = atof(optarg); break;
        case 'p': cfg.prio = atoi(optarg); break;
        case 'c': cfg.cpu = atoi(optarg); break;
        case 'T': cfg.period_ns = uint64_t(atof(optarg) * 1000.0); break;
        case 'D': cfg.deadline_ns = uint64_t(atof(optarg) * 1000.0); break;
        case 'o': cfg.csv = optarg; break;
        case 's': cfg.seed = unsigned(atoi(optarg)); break;
        case 'q': cfg.quiet = true; break;
        case 'n': cfg.dev = false; break;
        default: usage();
        }
    }
    const bool track = strcmp(cfg.mode, "track") == 0;
    if (!track && strcmp(cfg.mode, "jump") != 0)
        usage();

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    /* all memory up front: no page faults or allocation inside the loop */
    const size_t max_cycles = size_t(cfg.duration_s * 1e9 / double(cfg.period_ns)) + 16;
    samples.resize(max_cycles);
    if (mlockall(MCL_CURRENT | MCL_FUTURE) == -1)
        perror("mlockall (continuing)");

    /* setpoint output: shared memory, then the /dev/ruckig resource manager */
    shm_sp = &local_sp;
    int fd = shm_open(RUCKIG_SHM_NAME, O_RDWR | O_CREAT, 0644);
    if (fd != -1 && ftruncate(fd, sizeof(ruckig_setpoint)) == 0) {
        void *m = mmap(nullptr, sizeof(ruckig_setpoint), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED)
            shm_sp = static_cast<ruckig_setpoint *>(m);
    }
    if (shm_sp == &local_sp)
        perror("shm_open " RUCKIG_SHM_NAME " (continuing without it)");
    if (fd != -1)
        close(fd);
    memset((void *)shm_sp, 0, sizeof *shm_sp);
    shm_sp->dofs = DOFS;
    shm_sp->period_ns = uint32_t(cfg.period_ns);
    for (size_t i = 0; i < DOFS; i++) {
        shm_sp->min_position[i] = PMIN[i];
        shm_sp->max_position[i] = PMAX[i];
    }
    shm_sp->magic = RUCKIG_SETPOINT_MAGIC;
    if (cfg.dev && devruckig_start("/dev/ruckig", dev_format, dev_command, nullptr) == -1)
        perror("resmgr /dev/ruckig (continuing without it)");

    /* Ruckig: fixed DOFs -> std::array storage, no heap use in update() */
    Ruckig<DOFS> otg(double(cfg.period_ns) * 1e-9);
    InputParameter<DOFS> in;
    OutputParameter<DOFS> out;
    for (size_t i = 0; i < DOFS; i++) {
        in.current_position[i] = 0.0;
        in.current_velocity[i] = 0.0;
        in.current_acceleration[i] = 0.0;
        in.target_position[i] = 0.0;
        in.target_velocity[i] = 0.0;
        in.target_acceleration[i] = 0.0;
        in.max_velocity[i] = VMAX[i];
        in.max_acceleration[i] = AMAX[i];
        in.max_jerk[i] = JMAX[i];
    }
    std::mt19937 rng(cfg.seed);
    auto new_target = [&]() {
        for (size_t i = 0; i < DOFS; i++) {
            std::uniform_real_distribution<double> d(0.8 * PMIN[i], 0.8 * PMAX[i]);
            in.target_position[i] = d(rng);
        }
    };
    /* warm up code paths and caches before going real-time */
    {
        Ruckig<DOFS> w(double(cfg.period_ns) * 1e-9);
        InputParameter<DOFS> wi = in;
        OutputParameter<DOFS> wo;
        for (int k = 0; k < 200; k++) {
            new_target();
            wi.target_position = in.target_position;
            w.update(wi, wo);
        }
        for (size_t i = 0; i < DOFS; i++)
            in.target_position[i] = 0.0;
    }

    /* real-time: SCHED_FIFO at cfg.prio, pinned to one CPU */
    sched_param sp{};
    sp.sched_priority = cfg.prio;
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (err)
        fprintf(stderr, "SCHED_FIFO/%d: %s\n", cfg.prio, strerror(err));
    if (cfg.cpu >= 0 && ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << cfg.cpu)) == -1)
        perror("ThreadCtl(_NTO_TCTL_RUNMASK)");
    pthread_setname_np(pthread_self(), "rt_ruckig");

    pthread_t rep{};
    if (!cfg.quiet) {
        pthread_attr_t pa;
        pthread_attr_init(&pa);
        pthread_attr_setinheritsched(&pa, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&pa, SCHED_RR);
        sched_param rp{};
        rp.sched_priority = 10;
        pthread_attr_setschedparam(&pa, &rp);
        pthread_create(&rep, &pa, reporter, nullptr);
        pthread_attr_destroy(&pa);
    }

    printf("rt_ruckig: Ruckig %s, %zu DOF, mode %s, period %" PRIu64 " us, deadline %" PRIu64
           " us, SCHED_FIFO prio %d, cpu %d, %.0f s\n",
           "0.19.4", DOFS, cfg.mode, cfg.period_ns / 1000, cfg.deadline_ns / 1000, cfg.prio, cfg.cpu, cfg.duration_s);
    fflush(stdout);

    RTimer tm;
    if (rtimer_init(tm, cfg.prio) == -1) {
        perror("release timer");
        return 1;
    }
    const uint64_t retarget_cycles = uint64_t(cfg.retarget_s * 1e9 / double(cfg.period_ns));
    uint64_t prev_wake = 0, t_start = 0;
    size_t n = 0;
    int errors = 0;
    while (!stop_flag.load(std::memory_order_relaxed) && n < max_cycles - 1) {
        unsigned skipped = 0;
        uint64_t rel = rtimer_wait(tm, skipped);
        if (rel == 0)
            break;
        uint64_t wake = now_ns();
        if (n == 0)
            t_start = t_start_ns = rel;
        if (double(rel - t_start) >= cfg.duration_s * 1e9)
            break;
        uint16_t flags = skipped ? 4 : 0;

        /* targets: a random pose every retarget_s (jump), or a moving pose every cycle (track),
         * or whatever was written to /dev/ruckig */
        if (mailbox.pending.load(std::memory_order_acquire)) {
            for (size_t i = 0; i < DOFS; i++)
                in.target_position[i] = mailbox.target[i];
            mailbox.pending.store(0, std::memory_order_release);
            flags |= 8;
        } else if (track) {
            double t = double(rel - t_start) * 1e-9;
            for (size_t i = 0; i < DOFS; i++) {
                double w = 0.6 + 0.17 * double(i), a = 0.5 * PMAX[i];
                in.target_position[i] = a * std::sin(w * t + double(i));
                in.target_velocity[i] = a * w * std::cos(w * t + double(i));
            }
        } else if (n % retarget_cycles == 0 && n > 0) {
            new_target();
        }

        uint64_t c0 = ClockCycles();
        Result r = otg.update(in, out);
        uint64_t c1 = ClockCycles();
        if (r < 0)
            errors++;
        out.pass_to_input(in);

        /* publish the setpoint (seqlock) */
        ruckig_setpoint_begin(shm_sp);
        shm_sp->cycle = n;
        shm_sp->release_ns = rel;
        shm_sp->flags = RUCKIG_SP_RUNNING | (out.new_calculation ? RUCKIG_SP_NEW_CALC : 0) |
                        (r == Result::Finished ? RUCKIG_SP_REACHED : 0);
        for (size_t i = 0; i < DOFS; i++) {
            shm_sp->position[i] = out.new_position[i];
            shm_sp->velocity[i] = out.new_velocity[i];
            shm_sp->acceleration[i] = out.new_acceleration[i];
            shm_sp->target[i] = in.target_position[i];
        }
        ruckig_setpoint_end(shm_sp);
        uint64_t done = now_ns();

        Sample &s = samples[n];
        s.release_ns = rel;
        s.wake_ns = uint32_t(wake - rel);
        s.interval_ns = prev_wake ? uint32_t(wake - prev_wake) : uint32_t(cfg.period_ns);
        s.compute_ns = cyc_to_ns(c1 - c0);
        s.response_ns = uint32_t(done - rel);
        if (out.new_calculation)
            flags |= 1;
        if (done - rel > cfg.deadline_ns)
            flags |= 2;
        s.flags = flags;
        s.skipped = skipped;
        s.result = uint16_t(int(r) + 100);
        for (size_t i = 0; i < DOFS; i++) {
            s.pos[i] = float(out.new_position[i]);
            s.target[i] = float(in.target_position[i]);
        }
        prev_wake = wake;
        n++;
        n_samples.store(n, std::memory_order_release);
    }
    stop_flag.store(1);
    shm_sp->flags &= ~RUCKIG_SP_RUNNING;

    /* back to normal priority for the report */
    sp.sched_priority = 10;
    pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (!cfg.quiet)
        pthread_join(rep, nullptr);

    std::vector<double> comp, comp_calc, comp_samp, wake, jit, resp;
    size_t misses = 0, calcs = 0, skips = 0, skipped = 0;
    for (size_t i = 0; i < n; i++) {
        const Sample &s = samples[i];
        comp.push_back(s.compute_ns / 1000.0);
        (s.flags & 1 ? comp_calc : comp_samp).push_back(s.compute_ns / 1000.0);
        wake.push_back(s.wake_ns / 1000.0);
        if (i > 0)
            jit.push_back(std::fabs(double(s.interval_ns) - double(cfg.period_ns)) / 1000.0);
        resp.push_back(s.response_ns / 1000.0);
        misses += (s.flags & 2) != 0;
        calcs += (s.flags & 1) != 0;
        skips += (s.flags & 4) != 0;
        skipped += s.skipped;
    }
    const size_t due = n + skipped; // releases that fell due during the run
    printf("\n== rt_ruckig summary: %zu releases due (%.1f s), %zu cycles ran, %zu new trajectories, %d Ruckig errors\n",
           due, double(due) * double(cfg.period_ns) * 1e-9, n, calcs, errors);
    printf("  %-26s %8s %8s %8s %8s %8s %8s\n", "[us]", "min", "avg", "p50", "p99", "p99.9", "max");
    print_stat("ruckig update (all)", stats_of(comp));
    print_stat("ruckig update (new traj)", stats_of(comp_calc));
    print_stat("ruckig update (sampling)", stats_of(comp_samp));
    print_stat("release latency", stats_of(wake));
    print_stat("period jitter |dT-T|", stats_of(jit));
    print_stat("response (release->out)", stats_of(resp));
    printf("  deadline %" PRIu64 " us: %zu misses = %zu late + %zu releases that never ran (%zu overruns); %.4f%% of releases\n",
           cfg.deadline_ns / 1000, misses + skipped, misses, skipped, skips,
           due ? 100.0 * double(misses + skipped) / double(due) : 0.0);

    if (cfg.csv) {
        FILE *f = fopen(cfg.csv, "w");
        if (!f) {
            perror(cfg.csv);
            return 1;
        }
        fprintf(f, "cycle,t_ms,wake_us,interval_us,compute_us,response_us,new_calc,miss,skipped,external,result");
        for (size_t j = 0; j < DOFS; j++)
            fprintf(f, ",p%zu", j);
        for (size_t j = 0; j < DOFS; j++)
            fprintf(f, ",t%zu", j);
        fputc('\n', f);
        for (size_t i = 0; i < n; i++) {
            const Sample &s = samples[i];
            fprintf(f, "%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d", i, double(s.release_ns - t_start) * 1e-6,
                    s.wake_ns / 1000.0, s.interval_ns / 1000.0, s.compute_ns / 1000.0, s.response_ns / 1000.0,
                    (s.flags & 1) != 0, (s.flags & 2) != 0, int(s.skipped), (s.flags & 8) != 0,
                    int(s.result) - 100);
            for (size_t j = 0; j < DOFS; j++)
                fprintf(f, ",%.5f", s.pos[j]);
            for (size_t j = 0; j < DOFS; j++)
                fprintf(f, ",%.5f", s.target[j]);
            fputc('\n', f);
        }
        if (ferror(f) | fclose(f)) { // e.g. a full /data partition
            fprintf(stderr, "rt_ruckig: writing %s failed: %s\n", cfg.csv, strerror(errno));
            return 1;
        }
        printf("  wrote %zu rows to %s\n", n, cfg.csv);
    }
    return errors ? 1 : 0;
}
