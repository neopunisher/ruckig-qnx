# ruckig-qnx: Ruckig on QNX 8.0, with a 1 kHz real-time demo

**A QNX 8.0 port of [Ruckig](https://github.com/pantor/ruckig), the open-source online trajectory generator for robots, plus a hard-real-time
control loop that shows what it can do on QNX.**

Ruckig computes time-optimal, jerk-limited motion from *any* current state (position, velocity, acceleration) to a new
target, fast enough to call on every control cycle. A robot can therefore change its mind mid-motion and still move
smoothly. That makes it a good fit for QNX, where those control cycles run.

- **Port:** upstream Ruckig **v0.19.4**, pinned as a submodule, cross-compiled with the QNX SDP 8.0 toolchain for
  **x86_64 and aarch64le**. Three small patches are kept in `patches/`, and the core library needs **no source changes**.
- **Verified on QNX 8.0:** upstream's own test suite passes with the same 5,000,000 random trajectories as upstream CI
  (**15/15 test cases, 26,250,188 assertions**). All 12 examples and the benchmark run.
- **Real-time demo (`rt_ruckig`):** a 6-joint arm driven at **1 kHz** by a QNX timer pulse, SCHED_FIFO, pinned to a CPU.
  Re-planning the whole 6-DOF trajectory **every** cycle took **10.7 µs on average, 18.2 µs at p99.9 and 47.8 µs at most**
  over 59,999 cycles. With a CPU hog on the same core it missed **0 of 60,000** releases at priority 60, and **45%** at
  priority 10.
- **Reusable output:** each setpoint is published in shared memory (`/dev/shmem/ruckig_setpoint`, lock-free seqlock) and
  through a small QNX resource manager, **`/dev/ruckig`**: `cat` it to read the state, `echo` a pose into it to command
  the arm.

Category: **Open-Source Contribution & Ports**. Upstream: <https://github.com/pantor/ruckig>. MIT licensed.

![trajectory](docs/img/trajectory.png)

## What's in the repo

| path | what |
|---|---|
| `third_party/ruckig/` | upstream Ruckig, git submodule pinned to tag `v0.19.4` (`a8db97a4e9c5`), unmodified in git |
| `patches/0001-…libsocket…` | link `libsocket` on QNX for the cloud client (sockets are not in libc on QNX) |
| `patches/0002-…doctest…` | test suite: QNX pairs GCC with libc++; doctest needs `DOCTEST_CONFIG_USE_STD_HEADERS` |
| `patches/0003-…cloud…` | cloud client returns `Result::Error` instead of throwing when the request fails (not QNX-specific) |
| `cmake/qnx-x86_64.cmake`, `cmake/qnx-aarch64le.cmake`, `cmake/qnx-common.cmake` | CMake toolchain files for QNX SDP 8.0 (`qcc`/`q++`, GCC 12.2) |
| `CMakeLists.txt` | builds upstream (library, examples, tests, benchmark) and `demo/` |
| `demo/rt_ruckig.cpp` | **the QNX real-time demo**: timer pulse, SCHED_FIFO, CPU pinning, ClockCycles timing, stats, CSV |
| `demo/devruckig.c` | the `/dev/ruckig` resource manager (`resmgr_attach`, `iofunc_*`, `dispatch_*`) |
| `demo/setpoint.h` | the shared-memory setpoint layout plus seqlock read/write (plain C, for consumers) |
| `demo/setpoint_follow.c` | example consumer: maps joint setpoints to hobby-servo pulse widths (for a Pi 5 PWM driver) |
| `demo/cpu_hog.c` | background load for the isolation test |
| `scripts/` | `build.sh`, `apply-patches.sh`, `deploy.sh`, `run-upstream-tests.sh`, `run-demo-campaign.sh`, `qssh`, `vcpu-wait.sh` |
| `image-cfg/make-image.sh`, `docker/` | QNX 8.0 x86_64 QEMU image (`mkqnximage`) and a Docker/KVM runner for it |
| `results/qnx-x86_64/` | upstream tests, examples and benchmark run on QNX 8.0 (logs) |
| `results/demo/` | the four 60 s `rt_ruckig` runs (logs, per-cycle CSVs) and `summary.md` |
| `tools/plot_results.py` | charts in `docs/img/` from those CSVs |
| `docs/PORTING.md` | every change and every check, with the errors they fix |
| `docs/UPSTREAM.md` | upstream status: QNX build fix already merged upstream (pantor/ruckig#274); our cloud-client fix opened as [pantor/ruckig#278](https://github.com/pantor/ruckig/pull/278) |
| `video/` | demo video script and the tools that made it |

## Build and run

**Versions used:** QNX SDP 8.0 (QNX 8.0.0 target), the SDP's `qcc`/`q++` with **GCC 12.2.0** (`gcc_ntox86_64`,
`gcc_ntoaarch64le`) and LLVM libc++, CMake ≥ 3.15 (4.2 used) + Ninja. Host: Ubuntu Linux x86_64 with Docker and KVM.
Target: **QNX 8.0 x86_64 under QEMU/KVM**. aarch64le is cross-compiled only.

```sh
git clone --recursive <this repo> && cd ruckig-qnx      # or: git submodule update --init
source ~/qnx800/qnxsdp-env.sh                         # QNX SDP 8.0 environment
scripts/build.sh                                      # patches upstream, builds build/x86_64 and build/aarch64le
```

`scripts/build.sh` checks that `third_party/ruckig` is at the pinned commit, applies `patches/`, then runs for each architecture:

```sh
cmake -S . -B build/x86_64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/x86_64
```

and stages `bin/` (12 examples, `test-target`, `benchmark-target`, `rt_ruckig`, `cpu_hog`, `setpoint_follow`) and `lib/libruckig.so`
under `build/<arch>/stage`.

### Boot a QNX 8.0 target and deploy

```sh
image-cfg/make-image.sh                       # mkqnximage --type=qemu --arch=x86_64 -> image/output (needs SSH_KEY=~/.ssh/id_ed25519.pub)
HEADLESS=1 docker/run-qemu.sh image/output    # container "ruckig-qemu", 2 vCPUs on host cores 9-10, ssh on 127.0.0.1:2226
scripts/qssh uname -a                         # QNX ruckig-qnx 8.0.0 ... x86pc x86_64
scripts/deploy.sh x86_64                      # copies stage/ to /data/ruckig on the target
```

`docker/run-qemu.sh` builds a small QEMU image the first time and pins each vCPU to its own host core. Change the cores with
`QNX_CPUSET` and the ssh port with `SSH_PORT`. Stop the VM with `docker rm -f ruckig-qemu`.

### Run upstream's tests and examples on QNX

```sh
scripts/run-upstream-tests.sh results/qnx-x86_64           # test-target 5000000, every example, the benchmark
# or by hand:
scripts/qssh 'cd /data/ruckig && LD_LIBRARY_PATH=lib bin/test-target 5000000'
```

### Run the real-time demo

```sh
scripts/qssh 'cd /data/ruckig && LD_LIBRARY_PATH=lib bin/rt_ruckig --duration-s 60'
```

```
rt_ruckig: Ruckig 0.19.4, 6 DOF, mode jump, period 1000 us, deadline 500 us, SCHED_FIFO prio 60, cpu 0, 60 s
t=  5s  ruckig avg  0.23 max  24.67 us  new traj   1  jitter max    9.79 us  miss    0  [-#-|---] [-#-|---] [---|#--] [---|#--] [---#---] [---|#--]
...
== rt_ruckig summary: 60000 releases due (60.0 s), 60000 cycles ran, 30 new trajectories, 0 Ruckig errors
  [us]                            min      avg      p50      p99    p99.9      max
  ruckig update (all)            0.11     0.18     0.17     0.51     0.77    27.39
  ruckig update (new traj)       4.03    21.09    21.85    27.39    27.39    27.39
  ruckig update (sampling)       0.11     0.17     0.17     0.49     0.71     3.53
  release latency               48.47    50.33    50.29    55.15    59.17   107.18
  period jitter |dT-T|           0.00     1.04     0.82     6.08     9.88    57.45
  response (release->out)       48.66    50.56    50.51    55.71    60.48   107.91
  deadline 500 us: 0 misses = 0 late + 0 releases that never ran (0 overruns); 0.0000% of releases
```

(The progress line is from the 10 s take in the video. The summary is the 60 s run in `results/demo/rt.log`.)

Options: `--mode jump|track` (a random pose every `--retarget-s` seconds, or a target that moves every cycle so Ruckig re-plans
every 1 ms), `--prio`, `--cpu` (−1 = no pinning), `--period-us`, `--deadline-us`, `--csv FILE`, `--seed`, `--no-dev`.

While it runs, from another shell:

```sh
cat /dev/ruckig                               # cycle, and pos/vel/acc/target for every joint
echo "0.5 -0.5 1.0 0 0 0" > /dev/ruckig       # new target (rad); Ruckig re-plans from the current motion next cycle
echo home > /dev/ruckig
bin/setpoint_follow --count 5                 # shared-memory consumer: joint -> servo pulse width (500..2500 us)
```

The full measurement (four 60 s runs with and without a CPU hog) is `scripts/run-demo-campaign.sh results/demo 60`. The
charts come from `uv run tools/plot_results.py results/demo`.

## Results (QNX 8.0 x86_64, QEMU/KVM, Ryzen 9 3900X host)

**Upstream on QNX** (`results/qnx-x86_64/`):

| | result |
|---|---|
| `test-target 5000000` | **15/15 test cases, 26,250,188/26,250,188 assertions passed**, 21.9 s |
| 8 local examples (01, 02, 05, 06, 07, 09, 12, 13) | run to completion (exit 0); logs in `results/qnx-x86_64/example-*.log` |
| 4 cloud examples (03, 04, 08, 10: Ruckig Pro features computed by `api.ruckig.com`) | the QNX build reached the API over the network. The API answered HTTP 502 (also from Linux on the same day), and with patch 0003 the examples report it and exit cleanly |
| `benchmark-target` (7 DOF) | 9.42 ± 0.17 µs average per trajectory; the Linux host on the same CPU: 9.04 ± 0.11 µs |

**`rt_ruckig`**, 60 s per run, 1 kHz, 500 µs deadline (`results/demo/summary.md`):

| run | missed releases | Ruckig update p99.9 / max | period jitter p99.9 |
|---|---:|---:|---:|
| SCHED_FIFO 60, idle | **0 / 60,000** | 0.77 / 27.4 µs | 9.9 µs |
| SCHED_FIFO 60 + CPU hog (FIFO 20, same core) | **0 / 60,000** | 0.73 / 30.3 µs | 10.1 µs |
| SCHED_FIFO 60 + hog, **re-plan every cycle** | **2 / 60,000** | 18.2 / 47.8 µs | 10.4 µs |
| priority 10 (below the hog) + hog | **27,276 / 59,996 (45%)** | 0.75 / 28.0 µs | 5,016 µs |

![compute](docs/img/compute.png)
![isolation](docs/img/isolation.png)

The two misses in the re-plan run, and the rare long gaps, happened while Linux was not running the VM's vCPU. The host
was shared with other work. `scripts/vcpu-wait.sh` reads the host's `schedstat` and shows vCPU0 waiting 10–16 ms per
minute for a host CPU. Ruckig's own compute time stayed below 50 µs throughout.

## Where QNX is used (for reviewers)

- `cmake/qnx-*.cmake`: `CMAKE_SYSTEM_NAME QNX`, `qcc`/`q++` with `-Vgcc_ntox86_64` / `-Vgcc_ntoaarch64le`, `$QNX_TARGET` sysroot.
- `patches/0001`: `libsocket` on QNX; `patches/0002`: QNX's GCC + libc++ combination.
- `demo/rt_ruckig.cpp`:
  - `rtimer_init`/`rtimer_wait`: `ChannelCreate(_NTO_CHF_PRIVATE)`, `ConnectAttach`, `SIGEV_PULSE_INIT`, `TimerCreate`,
    `TimerSettime(TIMER_ABSTIME | TIMER_PRECISE)`, `MsgReceivePulse`, with releases aligned to the QNX clock tick;
  - `main`: `pthread_setschedparam(SCHED_FIFO)`, `ThreadCtl(_NTO_TCTL_RUNMASK)`, `ClockCycles()` with
    `SYSPAGE_ENTRY(qtime)->cycles_per_sec`, `mlockall`, `shm_open` (→ `/dev/shmem/ruckig_setpoint`).
- `demo/devruckig.c`: a QNX resource manager (`dispatch_create`, `resmgr_attach`, `iofunc_func_init`, `iofunc_attr_init`,
  `iofunc_read_verify`/`iofunc_write_verify`, `resmgr_msgget`, `MsgReply`, `dispatch_block`/`dispatch_handler`).
- `demo/cpu_hog.c`, `demo/setpoint_follow.c`: `ThreadCtl`, `ClockCycles`, shared memory consumer.
- `image-cfg/make-image.sh`: `mkqnximage --type=qemu --arch=x86_64` (QNX 8.0); `docker/run-qemu.sh`: the target.
- `results/`: logs from the QNX 8.0 target (`target.txt`: `uname -a`, `pidin info`).

## Next: servos on a Raspberry Pi 5

`demo/setpoint.h` is the interface for a hardware consumer. A QNX 8.0 PWM servo driver on a Raspberry Pi 5 can map the
shared-memory setpoint to pulse widths, as `setpoint_follow` already does on screen. The aarch64le build of everything here
is ready for it.

## License

MIT (`LICENSE`), matching upstream. Ruckig is © 2021 Lars Berscheid, MIT, and is included as an unmodified submodule. The
patches in `patches/` are derived from it and carry the same license.
