#!/usr/bin/env bash
# deploy.sh - copy build/<arch>/stage (bin/, lib/) to /data/ruckig on the QNX target over ssh.
# usage: scripts/deploy.sh [arch]       target: SSH_PORT (default 2226, the ruckig-qemu guest)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
ARCH=${1:-x86_64}
S=$ROOT/build/$ARCH/stage
[ -d "$S/bin" ] || { echo "no $S: run scripts/build.sh $ARCH first" >&2; exit 1; }
tar -C "$S" -cf - bin lib | "$ROOT/scripts/qssh" 'mkdir -p /data/ruckig && cd /data/ruckig && tar -xf - && ls bin lib | wc -l'
