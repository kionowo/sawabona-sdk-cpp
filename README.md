# Sawabona C++ SDK

A modern C++ (C++17) client for the [Sawabona](https://sawabona.dev) licensing
platform.

It is an idiomatic RAII facade over the [C SDK](https://github.com/kionowo/sawabona-sdk-c), which binds
the shared `sawabona-proof` kernel through its C ABI. Reusing the C client keeps
the proof + HTTP + cache logic single-sourced — the geometric proof is
byte-identical to every other SDK by construction — while this header gives you
`std::string`, `std::optional`, `std::vector`, exceptions and RAII.

## Install from the release archive

Each [GitHub release](https://github.com/kionowo/sawabona-sdk-cpp/releases)
carries one archive per platform, `sawabona-sdk-cpp-<version>-<target>.tar.gz`,
and a `SHA256SUMS` over all of them. An archive is self-contained: this
facade's header and static library, **the C SDK it was built against** (header,
static library, its `pkg-config` file and CMake package), the proof kernel's
header with its shared and static libraries (the
[`sawabona-proof-ffi`](https://github.com/kionowo/sawabona/releases/tag/sawabona-proof-ffi-v0.1.0)
release, as published), and this SDK's own `pkg-config` file and CMake
package. No separate C SDK download is needed: the facade mirrors the C SDK's
results and ships with the version it was compiled against. It is not on any
package registry.

The C SDK under it needs three system libraries at build and run time:
libcurl, cJSON and libsodium. On Debian/Ubuntu:

```sh
sudo apt-get install pkg-config libcurl4-openssl-dev libcjson-dev libsodium-dev
```

Download, check, extract:

```sh
V=0.1.0
T=x86_64-unknown-linux-gnu        # or aarch64-unknown-linux-gnu
curl -fLO https://github.com/kionowo/sawabona-sdk-cpp/releases/download/v$V/sawabona-sdk-cpp-$V-$T.tar.gz
curl -fLO https://github.com/kionowo/sawabona-sdk-cpp/releases/download/v$V/SHA256SUMS
sha256sum -c SHA256SUMS --ignore-missing
tar -xzf sawabona-sdk-cpp-$V-$T.tar.gz
SDK=$PWD/sawabona-sdk-cpp-$V-$T
```

```
sawabona-sdk-cpp-<version>-<target>/
  include/sawabona.hpp               this SDK
  include/sawabona.h                 the C SDK
  include/sawabona_proof.h           the kernel's header
  lib/libsawabona_cpp.a              this SDK (static)
  lib/libsawabona.a                  the C SDK (static)
  lib/libsawabona_proof_ffi.so       the kernel, shared
  lib/libsawabona_proof_ffi.a        the kernel, static
  lib/native-static-libs.txt         system libraries the static kernel needs
  lib/pkgconfig/sawabona-sdk-cpp.pc  requires sawabona-sdk.pc, beside it
  lib/pkgconfig/sawabona-sdk.pc
  lib/cmake/SawabonaSdkCpp/          loads lib/cmake/SawabonaSdk/, beside it
  lib/cmake/SawabonaSdk/
  examples/                          sawabona_smoke.cpp and its CMakeLists.txt
  LICENSE  NOTICE  README.md  RELEASE-NOTES.md  BUILD-INFO
```

Compile and link with `pkg-config`:

```sh
export PKG_CONFIG_PATH=$SDK/lib/pkgconfig
c++ -std=c++17 app.cpp $(pkg-config --cflags --libs sawabona-sdk-cpp) -o app
```

Or with CMake:

```cmake
find_package(SawabonaSdkCpp 0.1 REQUIRED)
target_link_libraries(app PRIVATE SawabonaSdkCpp::sawabona_cpp)
```

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=$SDK
cmake --build build
```

`examples/sawabona_smoke.cpp` builds either way. It needs no network and no
licence: it checks the kernel's golden proof and the signed-entitlement
known answer, and constructs a client for the hosted engine. The release
workflow runs exactly these commands against every archive before publishing
it.

**Shared or static kernel.** Both ways above link the kernel's shared library,
with an rpath to the archive's `lib/`, so the program runs in place. A program
shipped elsewhere carries `libsawabona_proof_ffi.so` beside it (and its own
rpath, for example `-Wl,-rpath,'$ORIGIN'`), or links the static kernel: with
CMake, `-DSAWABONA_SDK_STATIC_KERNEL=ON`; by hand, name the archives and the
kernel's system libraries instead of `-lsawabona_proof_ffi`:

```sh
c++ -std=c++17 app.cpp -I$SDK/include $SDK/lib/libsawabona_cpp.a $SDK/lib/libsawabona.a \
    $SDK/lib/libsawabona_proof_ffi.a $(cat $SDK/lib/native-static-libs.txt) \
    $(pkg-config --libs libcurl libcjson libsodium) -o app
```

## Supported platforms

| Platform | 0.1.0 |
|---|---|
| Linux x86_64, glibc (`x86_64-unknown-linux-gnu`) | release archive; built and tested on Ubuntu 24.04 |
| Linux arm64, glibc (`aarch64-unknown-linux-gnu`) | release archive; built and tested on Ubuntu 24.04 |
| macOS | no archive: the C SDK under this facade has no macOS release (its test suite relies on GNU ld's `--wrap` and on LeakSanitizer, which Apple's toolchain does not provide). |
| Windows | no archive: the C SDK under this facade does not build with MSVC (it uses POSIX interfaces: `unistd.h`, `pthread`, `flock`, `mkstemp`, `arpa/inet.h`). The facade itself is standard C++17. |

The kernel itself loads on glibc 2.28 and later (its release notes give the
floors); the static libraries are compiled on Ubuntu 24.04 and have not been
tested against an older glibc. musl (Alpine) is not supported.

## Building from a checkout

A C++17 compiler, a C compiler, `pkg-config`, the three libraries above, `curl`
and `sha256sum`. This SDK is a facade over the C SDK, and the conformance
vectors and the offline token KAT the tests read live in the engine's
repository; all three are checked out side by side, and the Makefile looks for
`../sawabona-sdk-c` and `../sawabona`:

```sh
git clone https://github.com/kionowo/sawabona.git
git clone --branch v0.1.0 https://github.com/kionowo/sawabona-sdk-c.git
git clone https://github.com/kionowo/sawabona-sdk-cpp.git
cd sawabona-sdk-cpp
make test     # fetch the released kernel, build the C SDK against it, then the facade, and run its test suites
make test-conformance   # the shared conformance vectors
make          # build build/libsawabona_cpp.a
make dist     # the release archive for this machine, under dist/
make consumer-smoke     # build examples/ against that archive, from a clean directory
```

`make ffi` (run by `make test`) runs `scripts/fetch-ffi.sh 0.1.0`: it
downloads the `sawabona-proof-ffi` archive for this machine from the engine's
release, checks that the release's `SHA256SUMS` is the copy pinned in
`third_party/sawabona-proof-ffi-0.1.0.SHA256SUMS` and that the archive matches
it, and extracts it to `third_party/sawabona-proof-ffi/`. The C SDK is then
built against that same kernel (`FFI_FROM=local` in its Makefile).

Where the kernel comes from is `FFI_FROM`:

- `release` (default): as above. `FFI_VERSION` picks the release.
- `local`: an archive already extracted at `FFI_PREFIX`, used as it is.
- `engine`: built with cargo in the engine checkout, as before the kernel was
  released, so a Rust toolchain: `make test FFI_FROM=engine`.

With the C SDK or the engine elsewhere, pass `C_SDK_DIR=` and
`SAWABONA_FFI_DIR=` to `make`. `make dist` packs the C SDK found at
`C_SDK_DIR` and refuses one whose `VERSION` is not `C_SDK_VERSION` (0.1.0).

The AddressSanitizer leak test runs under `setarch -R`, which turns address
randomisation off, when `setarch` works on the machine. GCC 12's
AddressSanitizer can hang forever on some kernels otherwise.

## Usage

```cpp
#include "sawabona.hpp"

sawabona::Config cfg;
cfg.server_url   = "https://api.sawabona.dev";   // the hosted engine: nothing to pin
cfg.license_key  = "saw_...";
cfg.product_slug = "my-product";

try {
    sawabona::Client client(cfg);
    auto v = client.validate();
    if (v.valid) {
        std::printf("plan=%s source=%s\n", v.plan.value_or("-").c_str(), v.source.c_str());
        if (v.has_feature("advanced_export")) { /* ... */ }
    }

    auto u = client.track_usage("api_call");
    if (u.offline()) { /* recorded locally; flushed on a later online call */ }

    if (!client.check_quota("api_call")) { /* over quota */ }
} catch (const sawabona::LicenseInvalid& e) {
    std::fprintf(stderr, "license invalid: %s\n", e.what());
} catch (const sawabona::Error& e) {
    std::fprintf(stderr, "sawabona error: %s\n", e.what());
}
```

## Trust and production

`validate()` reads the licence from a **signed entitlement** the SDK verifies
(through the C SDK / libsodium) against a public key **built into your
binary** — online **and on cache load** (a forged offline cache is rejected).
That is the only check that holds on a machine whose user wants the licence to
say more than it does: they can install a CA and answer any https request, so
a key fetched at run time anchors nothing, and neither does TLS. The `token`
JWT is HS256 and can't be verified client-side. The C SDK enforces all of the
below; this facade exposes it.

- **Hosted engine: nothing to pin.** For `api.sawabona.dev` the SDK trusts the
  hosted engine's key, embedded as `sawabona::kHostedKid` /
  `sawabona::kHostedPublicKeyB64`. It is added for `sawabona::kHostedHost`
  only (exact, case-insensitive), and merged with any pin.
  `client.trusts_kid(kid)` says which kids a client trusts.
- **Self-hosted engine: pin its key.** Get it from
  `GET https://<engine>/api/v1/catalog/public-key` →
  `{"public_key_b64": "...", "kid": "..."}` and embed `{kid → key}` as a
  build-time constant (pin the next one beside the current one before a
  rotation; never fetch it at run time):

  ```cpp
  cfg.server_url   = "https://licence.example.com";
  cfg.trusted_keys = { {"ed25519-catalog-1", PUBKEY_B64} };
  ```
- **Strict by default, everywhere.** A bad signature, an unknown `kid`, an
  expired entitlement, a device mismatch — **or an answer with no signed
  entitlement at all** — throws `sawabona::LicenseInvalid`, and an unsigned
  cache entry is never served. A client with no trust anchor (not the hosted
  engine, nothing pinned) throws `sawabona::Error` at construction, with a
  message that says how to fix it.
- **Development opt-ins, refused in production.**
  `cfg.allow_unsigned_fallback = true` accepts an online answer with no signed
  entitlement and a client with no anchor; `cfg.allow_insecure_http = true`
  accepts `http://` to a loopback address. Construction refuses both when the
  deployment is production.
- **One variable.** Production means `SAWABONA_ENVIRONMENT`, trimmed and
  case-insensitive, is `production`, `prod` or `staging` (empty counts as
  unset). Nothing else is read for this: `ENVIRONMENT` and `NODE_ENV` mean
  nothing to this SDK.

`sawabona::verify_entitlement(envelope_json, keys, now)` verifies an envelope
standalone.

## Verifying an offline token (no network)

A machine with no network gets its licence as a file: the offline token the
engine issues to `POST /api/v1/licenses/{id}/offline-token` (the vendor's
operator) or `POST /api/v1/licenses/self/offline-token` (the holder, where
the plan allows). `sawabona::verify_offline_token` reads it with nothing but
the bytes, the pinned keys and the clock. It needs no `Client` and opens no
connection; it runs the C SDK's `sawabona_verify_offline_token`.

```cpp
// Pinned in the build: the vendor's registered key, or the engine's catalogue
// key (`GET /api/v1/catalog/public-key`). Pin the next one beside the current
// one before a rotation.
const std::map<std::string, std::string> keys{{"ed25519-catalog-1", PUBKEY_B64}};
std::ifstream f(path, std::ios::binary);
std::string bytes((std::istreambuf_iterator<char>(f)), {});
try {
    auto licence = sawabona::verify_offline_token(bytes, keys, "my-product", std::time(nullptr));
    std::cout << licence.plan_slug << " until " << licence.expires_at << "\n";
} catch (const sawabona::OfflineTokenRefused& refused) {
    if (refused.reason() == sawabona::kOfflineTokenExpired) { /* ask for a new file */ }
    else std::cerr << refused.what() << "\n";
}
```

The keys are passed in code. Never read them from a file or the environment
the holder controls, and never fetch them: a key the program obtains at run
time is no anchor on a machine its holder owns. A pinned key that is not 32
bytes of base64 throws `sawabona::Error`, before the token is read.

The checks run in this order, and the first failure is thrown as
`sawabona::OfflineTokenRefused` (a `sawabona::Error`). Its `reason()` is a
stable code, never reworded; each one is also a `sawabona::kOfflineToken*`
constant:

| Check | `reason` when it fails |
|---|---|
| At most 64 KiB, JSON in UTF-8, no key written twice, no lone surrogate escape, the four envelope fields with their types, canonical base64, a 64-byte signature | `offline_token_unreadable` |
| `kid` is a pinned key | `offline_token_unknown_key` |
| The signature verifies over the decoded payload | `offline_token_signature_invalid` |
| `schema_version` 1 in the envelope and the payload, `token_type` `offline_license_token_v1` | `offline_token_unsupported` |
| No key written twice and no lone surrogate escape in the payload, every payload field present with its type, metadata an object of strings, quantity and max_activations whole numbers of at least 1, `issued_at` and `expires_at` as `YYYY-MM-DDTHH:MM:SSZ` | `offline_token_unreadable` |
| `product_slug` is the product passed | `offline_token_wrong_product` |
| `now` is not more than 300 s before `issued_at` | `offline_token_not_yet_valid` |
| `now` is before `expires_at` | `offline_token_expired` |

On success, `sawabona::OfflineLicence` carries `kid`, `license_id`,
`license_key_hash`, `tenant_id`, `product_slug`, `plan_slug`, `tier`,
`issued_at` and `expires_at` (unix seconds), `scope`: `std::nullopt` means the
whole product, a list names what of it the licence covers, in the vendor's
words; `metadata`: the vendor's own string entries, empty when there are none;
`quantity`: how many of the product the licence counts (seats, machines),
at least 1, or `std::nullopt` when it counts none; and `max_activations`: how
many machines the licence may run on, the engine's "Max activations", at least
1, or `std::nullopt` when the token states no ceiling, as tokens issued before
the field do. This facade skips any key of the C library's licence object it
does not know, whatever its type, and ships with the C SDK it was built for.

The machine's clock is the only one an air-gapped site has, so a holder who
sets it back extends the token. The token itself is bound to no machine: a
product that honours `max_activations` keeps its own count.

Every SDK checks itself against the same Known-Answer Test,
`sawabona/docs/security/offline_token_kat.json`, which the engine re-signs.
`make test-offline` runs it from the `sawabona` checkout beside this one.

## Thread safety

A `Client` is **not** thread-safe. It holds the C SDK client, whose validation
state (cached features, token) is mutated without locking, so a single `Client`
instance must not be shared across threads concurrently. Use one `Client` per
thread, or serialise access with your own mutex. (Distinct `Client` instances in
different threads are fine — global libcurl init is handled once internally.)

## Behaviour

Identical to the other SDKs — see the [C SDK README](https://github.com/kionowo/sawabona-sdk-c#readme)
for the validate / entitlement-verify / track_usage / check_quota / cache
semantics. This facade maps
the C result codes to exceptions: `400/401/403/404` → `sawabona::LicenseInvalid`,
whose `reason()` is the engine's stable code (for example `license_expired`) and
`status()` the HTTP status, empty / 0 when the refusal did not arrive in the
engine's error envelope; other failures → `sawabona::Error`; the offline-usage path returns a `Usage`
with `offline() == true` rather than throwing.

A refusal drops the licence at once: `has_feature()` is false, then the cached
token and usage spool are deleted, and this client reads no cache until an
online validation succeeds. If a file could not be deleted,
`e.cache_cleanup_error()` on the thrown error says which and why; the error
thrown is still the refusal.

`client.invalidate_cache()` drops the licence the same way. It throws
`sawabona::Error`, with `cache_cleanup_error()` set, when a file stayed on disk.
The licence is dropped either way.

## Related SDKs

Nine languages share the same kernel and surface; the list is in the engine's
[SDK index](https://docs.sawabona.dev/SDKS/). The Python, Rust and TypeScript
SDKs are on PyPI, crates.io and npm. The C, C++ and Ada SDKs are release
archives on GitHub: this one and the [Ada SDK](https://github.com/kionowo/sawabona-sdk-ada)
wrap the [C SDK](https://github.com/kionowo/sawabona-sdk-c), and their
archives carry it.

## License

Apache-2.0.
