# Upstream contribution status

Upstream: <https://github.com/pantor/ruckig>. Our fork for pull requests: <https://github.com/neopunisher/ruckig>.

| patch | upstream status |
|---|---|
| `0001` link `libsocket` on QNX | **already merged upstream** in [pantor/ruckig#274](https://github.com/pantor/ruckig/pull/274) (Nov 30, 2026, another contributor). It is the same change, found independently. It is on `main` but not in a release yet, so this port still applies it to v0.19.4 |
| `0002` `DOCTEST_CONFIG_USE_STD_HEADERS` on QNX | **already merged upstream** in the same PR #274 |
| `0003` cloud client: `Result::Error` instead of a `type_error` abort | **opened as [pantor/ruckig#278](https://github.com/pantor/ruckig/pull/278)** (Dec 13, 2026): branch `fix-cloud-client-null-response` on current `main`, tested on Linux (14/14 test cases, 26,250,173 assertions) and on QNX 8.0 |

When a release contains #274 and #278, `scripts/apply-patches.sh` can move to that tag and `patches/` can go.
The rest of this file is the plan as originally drafted. Its PR 1 turned out to be #274 already.


## Original draft

This is what the pull requests to <https://github.com/pantor/ruckig> were planned to contain.
It is kept small, so each part can be reviewed alone.

## PR 1: "Build on QNX (QNX SDP 8.0)"

**Changes** (patches `0001` and `0002` from this repo, ~9 lines of CMake):

```cmake
# in the BUILD_CLOUD_CLIENT block
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  target_link_libraries(ruckig PRIVATE socket)   # BSD sockets live in libsocket on QNX
endif()

# in the BUILD_TESTS block
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  # QNX pairs GCC with libc++; doctest only detects libc++ under clang
  target_compile_definitions(test-dependencies INTERFACE DOCTEST_CONFIG_USE_STD_HEADERS)
endif()
```

**Docs:** a short "QNX" paragraph in the README's installation section:

> Ruckig builds for QNX 8.0 with the SDP's `qcc` toolchain. Source `qnxsdp-env.sh`, then configure with a toolchain file
> that sets `CMAKE_SYSTEM_NAME QNX`, `CMAKE_CXX_COMPILER q++` and `CMAKE_CXX_COMPILER_TARGET gcc_ntox86_64` (or
> `gcc_ntoaarch64le`). The test suite passes on QNX 8.0 x86_64 with 5,000,000 random trajectories.

The toolchain files themselves (`cmake/qnx-*.cmake`) would be offered as `cmake/toolchains/` examples only if the
maintainer wants them. Many projects prefer not to ship toolchain files.

**Evidence for the PR description:** `results/qnx-x86_64/test-target.log` (15/15 test cases, 26,250,188 assertions),
the example logs, and the aarch64le cross-build.

## PR 2: "Cloud client: return Result::Error instead of throwing on a failed request"

Patch `0003` (4 lines). It is not QNX-specific: with `throw_error = false`, a non-200 answer from `api.ruckig.com` makes
`CalculatorCloud::calculate` index a null json, and the program aborts with `nlohmann::json type_error.305`. Reproducible
on Linux whenever the API is unreachable (it answered 502 on Dec 13, 2026). A regression test could point the client at
an unreachable host.

## Optional PR 3: CI job

A GitHub Actions job cannot download the QNX SDP without a license, so a CI build would need a self-hosted runner or the
QNX-provided container images. It would be suggested in the PR discussion rather than submitted unasked.

## Also upstream: doctest

doctest's libc++ detection (`#if DOCTEST_CLANG #include <ciso646>`) could include `<version>` (C++20) or `<ciso646>` for
all compilers. That would fix GCC + libc++ (QNX, and some Android/embedded toolchains) without per-project defines.
