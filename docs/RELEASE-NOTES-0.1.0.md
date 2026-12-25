# sawabona-sdk-cpp 0.1.0

First public release of the Sawabona C++ SDK (C++17), as prebuilt archives
attached to this GitHub release. It is not on any package registry.

## Archives

| Target | Archive |
|---|---|
| Linux x86_64 (glibc) | `sawabona-sdk-cpp-0.1.0-x86_64-unknown-linux-gnu.tar.gz` |
| Linux arm64 (glibc) | `sawabona-sdk-cpp-0.1.0-aarch64-unknown-linux-gnu.tar.gz` |

`SHA256SUMS` lists the SHA-256 of each archive: `sha256sum -c SHA256SUMS --ignore-missing`.

Each archive is self-contained and has one top-level directory,
`sawabona-sdk-cpp-0.1.0-<target>/`:

| Path | Content |
|---|---|
| `include/sawabona.hpp` | this SDK's header |
| `include/sawabona.h` | the C SDK's header |
| `include/sawabona_proof.h` | the proof kernel's header, byte for byte the one in the kernel release |
| `lib/libsawabona_cpp.a` | this SDK, static library |
| `lib/libsawabona.a` | the C SDK 0.1.0, static library |
| `lib/libsawabona_proof_ffi.so`, `lib/libsawabona_proof_ffi.a` | the proof kernel, shared and static, as released |
| `lib/native-static-libs.txt` | the system libraries the static kernel needs |
| `lib/pkgconfig/sawabona-sdk-cpp.pc`, `lib/pkgconfig/sawabona-sdk.pc` | `pkg-config --cflags --libs sawabona-sdk-cpp` (requires the C SDK's file, shipped beside it) |
| `lib/cmake/SawabonaSdkCpp/`, `lib/cmake/SawabonaSdk/` | `find_package(SawabonaSdkCpp)`: target `SawabonaSdkCpp::sawabona_cpp`, which links `SawabonaSdk::sawabona` |
| `examples/` | `sawabona_smoke.cpp` and its `CMakeLists.txt` |
| `LICENSE`, `NOTICE` | Apache-2.0; the NOTICE carries the C SDK's and ends with the kernel's |
| `README.md`, `RELEASE-NOTES.md`, `BUILD-INFO` | this SDK's README, these notes, the commits built |

The C SDK is bundled rather than required as a second download: the facade
converts the C SDK's structs and result codes and is built against one C SDK
version, here 0.1.0 (tag `v0.1.0` of kionowo/sawabona-sdk-c).

The libraries are static only. The `pkg-config` files and the CMake packages
link the kernel's shared library with an rpath to the archive's `lib/`;
`SAWABONA_SDK_STATIC_KERNEL=ON` links the static kernel instead.

Runtime and build dependencies taken from the system: libcurl, cJSON,
libsodium (found with `pkg-config`).

## Proof kernel

The archives carry `sawabona-proof-ffi` 0.1.0, downloaded from the release
[`sawabona-proof-ffi-v0.1.0`](https://github.com/kionowo/sawabona/releases/tag/sawabona-proof-ffi-v0.1.0)
of kionowo/sawabona and checked against the `SHA256SUMS` pinned in this
repository (`third_party/sawabona-proof-ffi-0.1.0.SHA256SUMS`). Kernel ABI
generation 2, proof protocol version 1.

## Platforms

- Linux x86_64 and arm64, glibc: built and tested on Ubuntu 24.04. The kernel
  loads on glibc 2.28 and later; the static libraries have not been tested
  against a glibc older than Ubuntu 24.04's.
- macOS and Windows: no archive in 0.1.0, because the C SDK under the facade
  has none (macOS: its test suite needs GNU ld's `--wrap` and LeakSanitizer;
  Windows: it does not build with MSVC, using POSIX interfaces).

## Building from a checkout

`make` now fetches the released kernel by default (`scripts/fetch-ffi.sh`,
into `third_party/sawabona-proof-ffi/`) and builds the sibling C SDK against
it; `FFI_FROM=engine` keeps the cargo build from an engine checkout, and
`FFI_FROM=local` takes an archive already extracted at `FFI_PREFIX`. New
targets: `make ffi`, `make dist` (the release archive) and
`make consumer-smoke`.

## How it was built and checked

Built by `.github/workflows/release.yml` from the tag `v0.1.0`, with
kionowo/sawabona-sdk-c checked out at `v0.1.0`, on GitHub's `ubuntu-24.04` and
`ubuntu-24.04-arm` runners. On each target, before packing: `make test` and
`make test-conformance`, with the conformance vectors and the offline token KAT
read from kionowo/sawabona at `sawabona-proof-ffi-v0.1.0`. After packing, on a
fresh runner of each target, the archive is extracted in an empty directory and
`examples/sawabona_smoke.cpp` is built and run four ways (`pkg-config`; CMake
with the shared kernel; CMake with the static kernel; by hand with the static
kernel), checking the kernel's golden GPV proof
`433b67c2c12e1d10ec6851de975731af7b5dd74e525c2428257b0a9ef9ddad9e` and the
signed-entitlement known answer.
