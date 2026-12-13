# rt_ruckig on QNX 8.0: measurement run (Dec 13, 2026)

Target: QNX 8.0.0 x86_64 (`uname -a`: `QNX ruckig-qnx 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`), 2 vCPUs under
QEMU/KVM in Docker on a Ryzen 9 3900X host that was also running other work (load average ~27).
vCPU0 pinned alone to host core 10 at nice -20. The control loop runs on QNX CPU 0.

Every run: 60 s, 1 kHz (1 ms period), 500 µs deadline, 6-DOF arm, `Ruckig<6>` online update every cycle,
seed 42. Logs: `<run>.log` (the once-per-second progress line was shortened after these runs, for the video; the measurement code is unchanged), per-cycle data: `<run>.csv.gz`. Produced by `scripts/run-demo-campaign.sh results/demo 60`.
"cpu_hog" = `cpu_hog --prio 20 --cpu 0 --busy-ms 5 --idle-ms 5` (SCHED_FIFO 20, same CPU as the loop).

| run | loop | load | releases due | missed (late + never ran) | Ruckig update p99.9 / max | period jitter p99.9 / max | host wait of vCPU0 |
|---|---|---|---:|---:|---:|---:|---:|
| `rt` | FIFO 60, mode jump | idle | 60,000 | **0** | 0.77 / 27.4 µs | 9.9 / 57 µs | 10.2 ms |
| `rt-hog` | FIFO 60, mode jump | cpu_hog | 60,000 | **0** | 0.73 / 30.3 µs | 10.1 / 361 µs | 11.9 ms |
| `track-hog` | FIFO 60, re-plan every cycle | cpu_hog | 60,000 | **2** (1 + 1), 0.0033% | 18.2 / 47.8 µs | 10.4 / 1,660 µs | 13.6 ms |
| `nort-hog` | FIFO 10 (below the hog) | cpu_hog | 59,996 | **27,276** (1 + 27,275), 45.5% | 0.75 / 28.0 µs | 5,016 / 7,223 µs | 16.4 ms |

Ruckig `update()` time, split by what it did (µs):

| | n | min | avg | p50 | p99 | p99.9 | max |
|---|---:|---:|---:|---:|---:|---:|---:|
| sample the current trajectory (`rt`) | 59,970 | 0.11 | 0.17 | 0.17 | 0.49 | 0.71 | 3.53 |
| new trajectory after a target jump (`rt`) | 30 | 4.03 | 21.09 | 21.85 | 27.39 | 27.39 | 27.39 |
| new trajectory every cycle (`track-hog`) | 59,999 | 4.81 | 10.72 | 10.91 | 15.90 | 18.15 | 47.80 |

Release latency (`rt`): min 48.5, avg 50.3, p99.9 59.2, max 107.2 µs. This includes a deliberate 50 µs lead: QNX timers
expire on the clock tick, so each release is placed 50 µs before a tick to keep its phase fixed (`rtimer_init`).
Measured against the tick it is about -2 / +9 µs at p99.9. Period jitter |interval - 1 ms| is the lead-free measure.

## Reading the results

- **Ruckig fits easily in a 1 kHz QNX loop.** Re-planning a full 6-DOF jerk-limited trajectory took at most 47.8 µs
  in 59,999 consecutive re-plans (p99.9 18.2 µs), under 5% of the 1 ms cycle. Sampling an existing trajectory is under 1 µs.
- **QNX priorities isolate the loop.** With a CPU hog on the same core, the loop at SCHED_FIFO 60 missed nothing in 60 s.
  The same loop at priority 10 (below the hog) missed 45% of its releases: it ran only in the hog's 5 ms idle windows.
- **The remaining outliers come from the VM host, not QNX.** The rare long gaps (max 1.66 ms in `track-hog`) are
  periods when Linux did not run vCPU0. `scripts/vcpu-wait.sh` reads the host's `/proc/<vcpu>/schedstat`: vCPU0 waited
  10–16 ms per minute for a host CPU, in ~1,800 involuntary preemptions. In an earlier 60 s `rt` run during heavier host
  load, vCPU0 waited 84 ms and the loop missed 56 of 60,000 releases (0.09%). Real hardware, or an isolated host core
  (`isolcpus`, SCHED_FIFO vCPU thread), removes this; we did not change the shared host's scheduler.
- `nort-hog` latency and compute look normal because they are measured only for cycles that ran; the damage is in the
  27,275 releases that never ran (counted as misses).

## Upstream benchmark on the same CPU (`benchmark-target`, 7 DOF, 32,768 trajectories x 20, normal priority)

| | average | worst |
|---|---:|---:|
| QNX 8.0 guest (`results/qnx-x86_64/benchmark.log`) | 9.42 ± 0.17 µs | 1,196 µs |
| Linux host, same Ryzen 3900X, host g++ build | 9.04 ± 0.11 µs | 1,034 µs |

The benchmark runs at normal priority on a busy host, so its worst case is a scheduling artefact on both systems.
