# Devpost entry text: ruckig-qnx

Paste-ready text for the Devpost form. Numbers come from the **QNX 8.0** runs in `results/qnx-x86_64/` and
`results/demo/` (Dec 13, 2026). Fill `[[YOUTUBE URL]]`.

---

## Project name

ruckig-qnx: jerk-limited robot motion, re-planned every millisecond on QNX 8.0

## Tagline (≤ 200 characters)

A QNX 8.0 port of Ruckig, the open-source online trajectory generator. Upstream's tests pass on QNX, and a 1 kHz SCHED_FIFO loop re-plans a 6-axis arm every cycle in under 50 µs.

## Category

- **Open-Source Contribution & Ports.**
- Upstream project: <https://github.com/pantor/ruckig> (MIT), ported at tag **v0.19.4**.
- Upstream pull request: https://github.com/pantor/ruckig/pull/278 (the cloud-client crash fix, patch 0003; open, awaiting review).
- Credit where due: upstream had already merged an equivalent QNX build fix on Nov 30, 2026
  (pantor/ruckig#274 by another contributor, the same two CMake changes as our patches 0001 and 0002). It is on `main` but
  not in a release yet, so this port pins v0.19.4 and applies them as patches. See `docs/UPSTREAM.md`.
- This is a separate project from Carter's other entries (/dev/llm, Jitterscope). It shares no code with them; only the
  QEMU runner scripts follow the same pattern.

## Inspiration

Robots need smooth motion: no jumps in velocity or acceleration, and jerk within limits, or motors, gears and payloads
suffer. Classic planners compute a path once, offline. Ruckig is different. It computes a time-optimal, jerk-limited
trajectory from *any* current state, in microseconds, so a controller can call it every cycle and re-plan whenever the target
changes, for example when a camera sees the part move. That is exactly the work QNX real-time systems do, but Ruckig had
no QNX build. We wanted to port it properly, prove it with upstream's own test suite, and show it doing its job inside a
real QNX control loop.

## What it does

- **Builds upstream Ruckig for QNX 8.0** (x86_64 and aarch64le) with the SDP toolchain from a pinned upstream release. The
  library, all examples, the full test suite and the benchmark are built. This repo is not a fork: it adds CMake toolchain
  files, three small patches and a build script.
- **Proves it on a QNX 8.0 target.** Upstream's test suite, with the same 5,000,000 random trajectories as upstream's CI:
  **15/15 test cases and 26,250,188 assertions pass**. The examples and benchmark run (9.4 µs per 7-DOF trajectory on QNX,
  9.0 µs on Linux on the same CPU).
- **`rt_ruckig`, a 1 kHz real-time demo built on QNX APIs.** A 6-joint arm. A QNX timer pulse releases each cycle,
  the loop runs SCHED_FIFO, pinned to one CPU, with memory locked. Every cycle calls Ruckig's online `update()` and
  publishes the setpoint. Targets change while the arm moves (a random pose every 2 s, or a target that moves every
  millisecond), and Ruckig re-plans from the current motion. It measures every cycle with `ClockCycles()`: Ruckig compute
  time, release latency, period jitter, response time, deadline misses and releases that never ran. It prints
  min/avg/p50/p99/p99.9/max and writes a CSV.
- **Shows what QNX priorities buy.** The same loop runs with a CPU hog (5 ms busy / 5 ms idle, priority 20) on the same
  core. At SCHED_FIFO 60 it misses nothing; at priority 10 it loses 45% of its cycles.
- **Makes the setpoint usable by other processes.** A lock-free shared-memory setpoint (`/dev/shmem/ruckig_setpoint`,
  plain-C header) for real-time consumers, and a tiny QNX resource manager, `/dev/ruckig`. `cat /dev/ruckig` shows every
  joint's position, velocity, acceleration and target. `echo "0.5 -0.5 1 0 0 0" > /dev/ruckig` commands a new pose, and
  the loop re-plans to it on the next cycle. `setpoint_follow` maps the setpoint to hobby-servo pulse widths: the hook for a
  Raspberry Pi 5 PWM servo driver.

Results on QNX 8.0 x86_64 (QEMU/KVM, 60 s per run, 1 kHz, 500 µs deadline, `results/demo/summary.md`):

| run | missed releases | Ruckig `update()` p99.9 / max | period jitter p99.9 |
|---|---:|---:|---:|
| SCHED_FIFO 60, idle | **0 / 60,000** | 0.77 / 27.4 µs | 9.9 µs |
| SCHED_FIFO 60 + CPU hog on the same core | **0 / 60,000** | 0.73 / 30.3 µs | 10.1 µs |
| SCHED_FIFO 60 + hog, **re-plan every cycle** (59,999 new trajectories) | **2 / 60,000** | 18.2 / 47.8 µs | 10.4 µs |
| priority 10, below the hog | **27,276 / 59,996 (45%)** | 0.75 / 28.0 µs | 5,016 µs |

A full 6-DOF re-plan averaged 10.7 µs and never took more than 47.8 µs, under 5% of the 1 ms cycle. The two misses in
the re-plan run happened while the Linux host was not running the VM's CPU (measured on the host from `schedstat`), not
inside QNX.

## How we built it

- **Toolchain:** `cmake/qnx-common.cmake` uses CMake's built-in QNX platform support: `qcc`/`q++` with
  `CMAKE_CXX_COMPILER_TARGET gcc_ntox86_64` or `gcc_ntoaarch64le` (→ `-V`), the `nto<arch>-ar/ranlib/strip` tools, and
  `$QNX_TARGET` as sysroot. `scripts/build.sh` checks the submodule pin, applies the patches and builds both
  architectures.
- **Porting (`docs/PORTING.md`):**
  - `0001`: the cloud client uses BSD sockets, which QNX keeps in `libsocket` (16 undefined symbols without it);
  - `0002`: QNX 8.0 pairs GCC with LLVM libc++. doctest only detects libc++ under clang, forward-declares
    `std::ostream`, and collides with libc++'s `std::__2` namespace. Fixed with `DOCTEST_CONFIG_USE_STD_HEADERS`;
  - `0003`: an upstream crash fix found on QNX: a failed cloud request aborted a non-throwing `Ruckig` through
    nlohmann::json. It now returns `Result::Error`.
  - The core algorithm needed no change. QNX's libm and libc++ pass the 1e-8 tolerance checks over 5 M random trajectories.
- **Target:** `mkqnximage --type=qemu --arch=x86_64` (QNX 8.0) booted under QEMU/KVM in Docker, with vCPUs pinned to host
  cores. Binaries are deployed over ssh. `scripts/run-upstream-tests.sh` and `scripts/run-demo-campaign.sh` run everything
  and collect the logs.
- **Real-time loop (`demo/rt_ruckig.cpp`):** `TimerCreate` + `TimerSettime(TIMER_ABSTIME | TIMER_PRECISE)` sends a pulse to
  a private channel (`ChannelCreate`, `ConnectAttach`, `SIGEV_PULSE_INIT`, `MsgReceivePulse`). Releases are aligned 50 µs
  before the QNX clock tick, so their phase is fixed. It also uses SCHED_FIFO, `ThreadCtl(_NTO_TCTL_RUNMASK)`, `mlockall`,
  and `ClockCycles()` with `SYSPAGE_ENTRY(qtime)->cycles_per_sec`. It uses `Ruckig<6>` with fixed-size storage (no heap in
  the loop), and a reporter thread at priority 10 prints the live line.
- **Resource manager (`demo/devruckig.c`):** `dispatch_create`, `resmgr_attach`, `iofunc_func_init`, custom `io_read` and
  `io_write` with `iofunc_*_verify`, `resmgr_msgget`, `MsgReply`. QNX message passing makes the handler inherit the
  client's priority, so a shell `cat` never competes with the 1 kHz loop.
- **Host tools:** `tools/plot_results.py` (matplotlib) for the charts, and `scripts/vcpu-wait.sh`, which reads the host's
  `/proc/<vcpu>/schedstat` to tell VM-host interference apart from guest behaviour.

## Challenges we ran into

- **GCC + libc++.** QNX 8.0's C++ runtime is LLVM libc++ under GCC, an unusual pair. The test suite failed with an
  avalanche of errors in `<variant>` and "`ostream` is ambiguous". The cause was doctest's libc++ detection, which only
  runs for clang.
- **The cloud examples crashed, on QNX and on Linux alike.** The QNX build did reach `api.ruckig.com` over the network,
  so the socket port worked. The server answered 502, and upstream's non-throwing error path then threw from
  nlohmann::json. We fixed it (patch 0003) and confirmed the 502 from Linux and `curl`, so we didn't blame QNX.
- **Counting misses honestly.** A loop that is blocked for 5 ms doesn't run 5 late cycles; it skips them. Our first
  version measured only the cycles that ran and reported almost no misses for the starved loop. Now every release that
  passes without running counts as a miss (27,275 in the priority-10 run).
- **A VM on a busy host.** Timing outliers came from Linux not scheduling the VM's CPU, not from QNX. We added host-side
  measurement (`schedstat` wait per vCPU) to every run, so we can tell the two apart instead of guessing.
- **Little things:** the QEMU image's `/data` partition is 63 MB, and a full disk silently truncated a CSV. The demo now
  checks `fclose()` and the campaign removes files after fetching them.

## Accomplishments that we're proud of

- Upstream's complete test suite at CI strength (26 million assertions) passes on QNX 8.0, with **zero changes to
  Ruckig's algorithm code**. The QNX-specific build changes are 9 lines of CMake.
- A full 6-DOF jerk-limited re-plan every millisecond, measured on QNX: 10.7 µs average and 47.8 µs worst over 59,999
  consecutive cycles.
- A clear before/after for QNX scheduling: 0 vs 27,276 missed releases with the same load, only the priority changed.
- A setpoint interface any process can use: lock-free shared memory for real-time code, and a `/dev/ruckig` device you
  can `cat` and `echo` into.

## What we learned

- Porting a modern C++20 library to QNX 8.0 is mostly toolchain work. CMake's QNX support plus `qcc -V` does most of it.
  The real surprises were at the library edges (sockets in `libsocket`, the GCC/libc++ pairing) rather than in the math.
- Ruckig is fast enough that the trajectory generator is not the bottleneck at 1 kHz. Scheduling is, and that is the part
  QNX controls.
- Timer pulses on QNX fire on the clock tick. Aligning releases just before a tick makes latency constant and easy to
  reason about.

## What's next

- Run the aarch64le build on a **Raspberry Pi 5 with QNX 8.0** and drive real servos from the shared-memory setpoint
  (`setpoint_follow` already computes the pulse widths).
- Get the cloud-client fix (pantor/ruckig#278) merged, move the pin to the first release that has #274 and #278, and drop the patches.
- Suggest the GCC + libc++ detection fix to doctest itself.
- Use waypoints and position limits from the shared memory interface, and a `/dev/ruckig` command for velocity mode.

## Built with

`qnx` `qnx-8.0` `qnx-sdp` `c++20` `c` `cmake` `ruckig` `qemu` `kvm` `docker` `python` `matplotlib` `real-time` `robotics`

## Links

- Code (public, MIT): https://github.com/neopunisher/ruckig-qnx
- Demo video (YouTube, public, under 3 minutes): [[YOUTUBE URL]]
- Upstream project: <https://github.com/pantor/ruckig>
- Upstream pull request: https://github.com/pantor/ruckig/pull/278

## QNX evidence (where reviewers can verify the QNX connection)

- `cmake/qnx-x86_64.cmake`, `cmake/qnx-aarch64le.cmake`, `cmake/qnx-common.cmake`: QNX SDP 8.0 toolchain (`qcc`/`q++`, `gcc_ntox86_64`, `gcc_ntoaarch64le`)
- `patches/0001-cmake-link-libsocket-on-QNX-for-cloud-client.patch`, `patches/0002-test-use-std-headers-for-doctest-on-QNX-libcxx.patch`: the QNX port changes. `docs/PORTING.md` explains each one
- `demo/rt_ruckig.cpp`: `rtimer_init` / `rtimer_wait` (`TimerCreate`, `TimerSettime(TIMER_ABSTIME|TIMER_PRECISE)`, `ChannelCreate`, `ConnectAttach`, `SIGEV_PULSE_INIT`, `MsgReceivePulse`), `main` (`SCHED_FIFO`, `ThreadCtl(_NTO_TCTL_RUNMASK)`, `ClockCycles`, `SYSPAGE_ENTRY(qtime)`, `mlockall`, `shm_open`)
- `demo/devruckig.c`: the `/dev/ruckig` resource manager (`resmgr_attach`, `iofunc_*`, `dispatch_*`, `resmgr_msgget`, `MsgReply`)
- `image-cfg/make-image.sh`: `mkqnximage` QNX 8.0 x86_64 QEMU image; `docker/run-qemu.sh`: the QEMU/KVM target
- `results/qnx-x86_64/`: upstream test suite, examples and benchmark run on QNX 8.0 (`target.txt`: `QNX ruckig-qnx 8.0.0 … x86_64`)
- `results/demo/`: four 60 s real-time runs on QNX 8.0 (logs, per-cycle CSVs, `summary.md`)
- Build/run instructions: `README.md`. QNX version: 8.0 (SDP 8.0). Target: QEMU x86_64 under KVM (aarch64le cross-compiled). Toolchain: QNX SDP 8.0 `qcc`/`q++`, GCC 12.2.0, libc++. Host: Ubuntu Linux x86_64.

---

## Carter must confirm

- [x] Public repo created and pushed: https://github.com/neopunisher/ruckig-qnx (MIT license detected by GitHub).
- [x] Upstream PR opened: https://github.com/pantor/ruckig/pull/278.
- [ ] Fill `[[YOUTUBE URL]]`; search for `[[` before submitting.
- [ ] Video (`video/out/ruckig-qnx-demo.mp4`) uploaded **public** on YouTube; it is under 3:00 and shows QNX 8.0 running (`uname -a`).
- [ ] Category: Open-Source Contribution & Ports.
- [ ] Submitted by Tue Dec 15, 1:00 PM CT.
