#!/usr/bin/env bash
# apply-patches.sh - fetch upstream Ruckig at the pinned tag and apply the QNX
# patches from patches/ (idempotent: already-applied patches are skipped).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
UP=$ROOT/third_party/ruckig
PIN_TAG=v0.19.4
PIN_SHA=a8db97a4e9c55e5160a3855f739fa3b270df8e4c
if [ ! -e "$UP/CMakeLists.txt" ]; then
  git -C "$ROOT" submodule update --init third_party/ruckig 2>/dev/null || \
    git clone --branch "$PIN_TAG" https://github.com/pantor/ruckig "$UP"
fi
have=$(git -C "$UP" rev-parse HEAD)
[ "$have" = "$PIN_SHA" ] || { echo "third_party/ruckig is at $have, expected $PIN_TAG ($PIN_SHA)" >&2; exit 1; }
for p in "$ROOT"/patches/*.patch; do
  if git -C "$UP" apply --reverse --check "$p" 2>/dev/null; then
    echo "already applied: $(basename "$p")"
  else
    git -C "$UP" apply "$p" && echo "applied: $(basename "$p")"
  fi
done
