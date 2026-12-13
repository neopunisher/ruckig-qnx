#!/usr/bin/env bash
# run-upstream-tests.sh - run upstream Ruckig's test suite (with the same 5,000,000
# random trajectories as upstream CI), all built examples and the benchmark on the
# QNX target, and save the logs.
# usage: scripts/run-upstream-tests.sh results/qnx-x86_64 [NUM_TRAJECTORIES]
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?output dir}; N=${2:-5000000}
mkdir -p "$OUT"
Q="$ROOT/scripts/qssh"
ENV='cd /data/ruckig && export LD_LIBRARY_PATH=/data/ruckig/lib'
{ echo "# target"; $Q 'uname -a; pidin info | head -4'; echo "# host"; date -u; source ~/qnx800/qnxsdp-env.sh >/dev/null 2>&1; qcc -V 2>&1 | head -3; } > "$OUT/target.txt"
echo "== test-target $N (upstream CI uses 5000000)"
$Q "$ENV && time bin/test-target $N" > "$OUT/test-target.log" 2>&1; echo "exit $?" >> "$OUT/test-target.log"
tail -6 "$OUT/test-target.log"
: > "$OUT/examples.log"
for ex in $($Q 'ls /data/ruckig/bin' | grep '^example-'); do
  printf '\n===== %s\n' "$ex" >> "$OUT/examples.log"
  if $Q "$ENV && bin/$ex" > "$OUT/$ex.log" 2>&1; then st=PASS; else st="FAIL($?)"; fi
  # examples 03/04/08/10 are Ruckig Pro features computed remotely by api.ruckig.com
  if grep -q "could not reach cloud API" "$OUT/$ex.log"; then
    st="$st, cloud API answered: $(grep -o 'error code: [0-9]*' "$OUT/$ex.log" | head -1)"
  fi
  tail -4 "$OUT/$ex.log" >> "$OUT/examples.log"
  printf '%-48s %s  (%s lines)\n' "$ex" "$st" "$(wc -l < "$OUT/$ex.log")" | tee -a "$OUT/examples-summary.txt"
done
echo "== benchmark-target"
$Q "$ENV && bin/benchmark-target" > "$OUT/benchmark.log" 2>&1 || true
cat "$OUT/benchmark.log"
