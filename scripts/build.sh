#!/usr/bin/env bash
# build.sh - cross-compile upstream Ruckig (library, examples, tests, benchmark)
# and the QNX real-time demo for QNX 8.0 with the SDP toolchain.
#
# usage: scripts/build.sh [x86_64|aarch64le ...]      (default: both)
#   output: build/<arch>/  (bin/ and lib/ staged in build/<arch>/stage)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDP=${QNX_SDP:-$HOME/qnx800}
# shellcheck disable=SC1091
source "$SDP/qnxsdp-env.sh" >/dev/null
"$ROOT/scripts/apply-patches.sh"
ARCHS=("$@"); [ ${#ARCHS[@]} -gt 0 ] || ARCHS=(x86_64 aarch64le)
for arch in "${ARCHS[@]}"; do
  B=$ROOT/build/$arch
  cmake -S "$ROOT" -B "$B" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/qnx-$arch.cmake" \
    -DCMAKE_BUILD_TYPE=Release
  cmake --build "$B" 2>&1 | tee "$B/build.log" | grep -E "^\[|error|FAILED" | tail -3
  [ "${PIPESTATUS[0]}" = 0 ] || { echo "build failed for $arch, see $B/build.log" >&2; exit 1; }
  S=$B/stage; rm -rf "$S"; mkdir -p "$S/bin" "$S/lib"
  cp "$B"/third_party/ruckig/libruckig.so* "$S/lib/"
  find "$B/third_party/ruckig" -maxdepth 1 -type f -perm -u+x \( -name 'example-*' -o -name 'test-target' -o -name 'benchmark-target' \) -exec cp {} "$S/bin/" \;
  find "$B/demo" -maxdepth 1 -type f -perm -u+x -exec cp {} "$S/bin/" \;
  echo "== $arch: $(ls "$S/bin" | wc -l) programs + $(ls "$S/lib") in $S"
  file "$S/lib/libruckig.so" "$S/bin/rt_ruckig" 2>/dev/null | sed "s|$S/||"
done
