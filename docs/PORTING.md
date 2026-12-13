# Porting Ruckig to QNX 8.0

Upstream: <https://github.com/pantor/ruckig>, tag **v0.19.4** (commit `a8db97a4e9c55e5160a3855f739fa3b270df8e4c`), MIT.
It is a git submodule at `third_party/ruckig`, pinned to that commit. `scripts/apply-patches.sh` checks the pin and applies
`patches/*.patch` to it (idempotent). This repository is not a fork: it holds only the QNX build layer, the patches, the
demo and the results.

Toolchain: QNX SDP 8.0, `qcc`/`q++` front end with GCC 12.2.0 (`gcc_ntox86_64`, `gcc_ntoaarch64le`), LLVM libc++
(`std::__2`), CMake 4.2 with Ninja on an Ubuntu x86_64 host.

## Summary

| what | needed for QNX? | how |
|---|---|---|
| CMake toolchain | yes | `cmake/qnx-common.cmake` + `qnx-x86_64.cmake` / `qnx-aarch64le.cmake` |
| core library (`src/ruckig/*.cpp`, headers) | **no source changes** | builds warning-free except one GCC false positive (below) |
| cloud client (`BUILD_CLOUD_CLIENT=ON`, the default) | link `libsocket` | `patches/0001` |
| test suite (doctest) | define `DOCTEST_CONFIG_USE_STD_HEADERS` | `patches/0002` |
| cloud client error path | not QNX-specific; crash fix | `patches/0003` |
| examples, benchmark | no changes | |

Result on QNX 8.0 x86_64 (QEMU/KVM): the upstream test suite passes with the same 5,000,000 random trajectories as
upstream CI (15/15 test cases, 26,250,188/26,250,188 assertions, `results/qnx-x86_64/test-target.log`). All 12 built
examples run. The aarch64le build compiles and links the same 17 programs (not run, see "Not done").

## The toolchain files

CMake already knows QNX (`Platform/QNX.cmake`, compiler id `QCC`). The toolchain file only has to:

- set `CMAKE_SYSTEM_NAME QNX`, and point `CMAKE_C/CXX_COMPILER` at the SDP's `qcc` / `q++` (`$QNX_HOST/usr/bin`);
- choose the back end with `CMAKE_<LANG>_COMPILER_TARGET` = `gcc_ntox86_64` or `gcc_ntoaarch64le`. CMake passes it to
  qcc as `-V<target>`;
- use the matching `nto<arch>-ar`, `-ranlib` and `-strip`;
- set the sysroot and find-root paths to `$QNX_TARGET` (`$QNX_TARGET/<arch>` holds the libraries).

It refuses to configure unless `qnxsdp-env.sh` has been sourced (`QNX_HOST` and `QNX_TARGET` set).

> **Upstream status:** patches 0001 and 0002 are the same changes upstream merged on `main` in
> [pantor/ruckig#274](https://github.com/pantor/ruckig/pull/274) (Nov 30, 2026), after v0.19.4. Patch 0003 is open as
> [pantor/ruckig#278](https://github.com/pantor/ruckig/pull/278). See `docs/UPSTREAM.md`.

## Patch 0001: `libsocket` for the cloud client

Ruckig's cloud client (`src/ruckig/cloud_client.cpp`, which uses `cpp-httplib`) calculates Ruckig Pro features (waypoints,
per-section minimum duration) through `api.ruckig.com`. On QNX the BSD socket API (`socket`, `connect`, `getaddrinfo`,
`getifaddrs`, `inet_ntop`, …) lives in `libsocket`, not in libc. Without the patch every example fails to link:

```
x86_64-pc-nto-qnx8.0.0-ld: libruckig.so: undefined reference to `socket'
x86_64-pc-nto-qnx8.0.0-ld: libruckig.so: undefined reference to `getaddrinfo'   (16 symbols)
```

Fix: `if(CMAKE_SYSTEM_NAME STREQUAL "QNX") target_link_libraries(ruckig PRIVATE socket)` in the `BUILD_CLOUD_CLIENT`
block. The library still builds with `-DBUILD_CLOUD_CLIENT=OFF` and no patch. With the patch, the QNX build makes real HTTP
requests from the guest (DNS through `io-sock`, TCP, HTTP). The cloud examples got an HTTP response from
`api.ruckig.com`, which was answering **502 Bad Gateway** on Dec 13, 2026. The same 502 came back from a Linux build and from
`curl` on the host, so the server side was down. It was not a QNX problem.

## Patch 0002: doctest and libc++ under GCC

QNX 8.0 pairs **GCC** with **LLVM libc++** (`std::__2` inline namespace). doctest forward-declares `std::ostream`,
`std::basic_ostream`, `std::tuple`, … unless it detects libc++. It only looks for `_LIBCPP_VERSION` after including
`<ciso646>` under clang (`doctest.h` ~line 498). With GCC and libc++, it forward-declares into `std::` and collides with
libc++'s inline namespace:

```
doctest.h:3341:9: error: reference to 'ostream' is ambiguous
c++/v1/__fwd/ostream.h:24:7: note: candidates are: 'using ostream = class std::__2::basic_ostream<char>'
c++/v1/variant:357:114: error: template argument 2 is invalid
```

(plus a cascade such as `'integrate' was not declared in this scope`). Fix: define `DOCTEST_CONFIG_USE_STD_HEADERS` for
the `test-dependencies` target on QNX, which makes doctest include the real `<ostream>`/`<istream>`. The vendored
`doctest.h` is not modified. A doctest-side fix would be to include `<ciso646>`/`<version>` for every compiler before the
check.

## Patch 0003: cloud client error path (not QNX-specific)

When the cloud request fails and `throw_error` is false, `CloudClient::post` prints the error and returns an empty
(null) json. `CalculatorCloud::calculate` then indexes it (`result["profiles"]`), and nlohmann::json throws
`type_error.305` from an otherwise non-throwing `Ruckig<..., false>`. The process aborts with `terminate called after
throwing an instance of 'nlohmann::json_abi_v3_11_3::detail::type_error'` (seen on QNX and Linux alike). Fix: return
`Result::Error` when the response is null. The 4 cloud examples now report the 502 and exit normally.

## What was checked and needed no change

- **Core sources and headers** (`brake`, `position_*`, `velocity_*`, `roots.hpp`, `profile.hpp`): C++20, `<cmath>`,
  `<array>`, `<optional>`, `std::tuple`, `std::chrono`. All of them are available in QNX's libc++ and libm. No `-lm` is needed:
  `q++` links `libm.so.3` and `libc++.so.2` automatically (`ldd` on the target, `results/qnx-x86_64/`).
- **Floating point**: the test suite compares positions to 1e-8 over 5 M random trajectories. It passes
  against upstream's expectations, so QNX's libm (`sqrt`, `cbrt`, `acos`, `cos`, `pow`) behaves as on Linux.
- **`std::chrono::high_resolution_clock`** (used for `OutputParameter::calculation_duration`) works on QNX: the examples
  print sensible microsecond timings.
- **Shared library**: `libruckig.so` builds with `-fPIC` and loads through `LD_LIBRARY_PATH` on the target.
  `-DBUILD_SHARED_LIBS=OFF` builds `libruckig.a` and all programs too. With `-DBUILD_CLOUD_CLIENT=OFF -DBUILD_TESTS=OFF`,
  unpatched upstream builds for QNX as is.
- **Real-time safety**: with a fixed DOF count (`Ruckig<6>`) all state is in `std::array`. `rt_ruckig` locks memory
  (`mlockall`) and warms up before going SCHED_FIFO. In 60,000-cycle runs, sampling an existing trajectory never took more than 4.9 µs (max over the four runs).
- **Warnings**: a clean build has 0 warnings for aarch64le. For x86_64, the only warning (38 instances, all the same kind) is GCC 12's `-Walloc-size-larger-than` inside libc++'s
  `vector::assign`, reached through Ruckig's `std::vector` waypoint members. It is a known GCC false positive with libc++
  (the size comes from a path that is never taken), not a Ruckig bug.
- **Python wrapper** (`BUILD_PYTHON_MODULE`, nanobind) was not built: the QNX target has no Python development headers.
  It is off by default upstream as well.

## Not done / limits

- **aarch64le was cross-compiled, not run.** `mkqnximage --type=qemu --arch=aarch64le` needs the QEMU `virt` BSP
  (`startup-qemu-virt`), which is not installed in this SDP. All 17 programs, `libruckig.so`, the tests and the demo build
  for aarch64le (`scripts/build.sh aarch64le`). Running them on a Raspberry Pi 5 with QNX 8.0 is the next step.
- **Timing was measured in a VM** on a shared host (see `results/demo/summary.md`). Its rare outliers are host
  scheduling, measured from the host side by `scripts/vcpu-wait.sh`.
