#!/usr/bin/env bash
# run-demo-campaign.sh - run rt_ruckig on the QNX target in four configurations
# and fetch logs + per-cycle CSVs:
#   rt          SCHED_FIFO prio 60, idle system                       (baseline)
#   rt-hog      prio 60, cpu_hog (FIFO 20, 5 ms busy / 5 ms idle) on the same CPU
#   nort-hog    the same loop at prio 10, below the hog               (what RT priority buys)
#   track-hog   prio 60 + hog, target moves every cycle -> Ruckig re-plans every 1 ms (worst case)
# usage: [RUNS="rt rt-hog nort-hog track-hog"] scripts/run-demo-campaign.sh results/demo [DURATION_S]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?output dir}; D=${2:-30}
mkdir -p "$OUT"
Q="$ROOT/scripts/qssh"
ENV='cd /data/ruckig && export LD_LIBRARY_PATH=/data/ruckig/lib'
$Q 'uname -a' > "$OUT/target.txt"
run() { # name, rt_ruckig args, hog (0/1)
  local name=$1 args=$2 hog=$3 cmd
  cmd="$ENV && "
  [ "$hog" = 1 ] && cmd+="(bin/cpu_hog --prio 20 --cpu 0 --busy-ms 5 --idle-ms 5 --duration-s $((D + 3)) &) && sleep 1 && "
  cmd+="bin/rt_ruckig --duration-s $D --cpu 0 --csv /data/$name.csv $args"
  echo "== $name: rt_ruckig $args$([ "$hog" = 1 ] && echo ' + cpu_hog prio 20 on cpu0')" | tee "$OUT/$name.log"
  local before; before=$("$ROOT/scripts/vcpu-wait.sh" 2>/dev/null | grep CPU_0 || true)
  $Q "$cmd" 2>&1 | tee -a "$OUT/$name.log" | sed -n '/== rt_ruckig summary/,$p'
  local after; after=$("$ROOT/scripts/vcpu-wait.sh" 2>/dev/null | grep CPU_0 || true)
  if [ -n "$before" ] && [ -n "$after" ]; then  # host-side: did Linux keep the RT vCPU waiting?
    echo "$before $after" | awk '{printf "  host: vCPU0 (runs cpu0 = the RT loop) waited %.1f ms for a host CPU, %d involuntary host preemptions\n", ($7-$3)/1e6, $8-$4}' | tee -a "$OUT/$name.log"
  fi
  $Q "cat /data/$name.csv && rm /data/$name.csv" < /dev/null | gzip -9 > "$OUT/$name.csv.gz"   # /data is only 63 MB
  sleep 3
}
RUNS=${RUNS:-rt rt-hog nort-hog track-hog}
for r in $RUNS; do
  case $r in
    rt)        run rt        "--prio 60" 0 ;;
    rt-hog)    run rt-hog    "--prio 60" 1 ;;
    nort-hog)  run nort-hog  "--prio 10" 1 ;;
    track-hog) run track-hog "--prio 60 --mode track" 1 ;;
  esac
done
