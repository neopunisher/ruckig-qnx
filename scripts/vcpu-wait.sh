#!/usr/bin/env bash
# vcpu-wait.sh - host-side view of the hypervisor: print, for each vCPU thread of
# the ruckig-qemu container, "name run_ns wait_ns nonvoluntary_switches" from
# /proc/<tid>/schedstat (wait_ns = time the vCPU was runnable but a host CPU was
# busy with something else). Take it before and after a run and subtract: wait the
# guest cannot see, and which shows up there as late timers / skipped releases.
set -euo pipefail
P=$(docker inspect -f '{{.State.Pid}}' "${RUCKIG_CONTAINER:-ruckig-qemu}")
for t in /proc/"$P"/task/*; do
  n=$(cat "$t/comm")
  case "$n" in "CPU "*"/KVM") read -r run wait _ < "$t/schedstat"
    echo "${n// /_} $run $wait $(awk '/nonvoluntary/{print $2}' "$t/status")";; esac
done
