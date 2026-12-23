# Sawabona C++ SDK

A modern C++ (C++17) client for the [Sawabona](https://sawabona.dev) licensing
platform.

It is an idiomatic RAII facade over the [C SDK](https://github.com/kionowo/sawabona-sdk-c), which binds
the shared `sawabona-proof` kernel through its C ABI. Reusing the C client keeps
the proof + HTTP + cache logic single-sourced — the geometric proof is
byte-identical to every other SDK by construction — while this header gives you
`std::string`, `std::optional`, `std::vector`, exceptions and RAII.

## Dependencies

- The [C SDK](https://github.com/kionowo/sawabona-sdk-c) (and through it `libsawabona_proof_ffi`, libcurl, cJSON, libsodium).
- A C++17 compiler, a C compiler, `pkg-config`, and a Rust toolchain (`cargo`), with which `make` builds the kernel's C ABI.

On Debian/Ubuntu: `apt-get install pkg-config libcurl4-openssl-dev libcjson-dev libsodium-dev`.

## Getting the source

It is not on any package registry. This SDK is a facade over the C SDK, which binds
the proof kernel built from the engine's repository. All three are checked out side by side —
the Makefile looks for `../sawabona-sdk-c` and `../sawabona`:

```sh
git clone https://github.com/kionowo/sawabona.git
git clone https://github.com/kionowo/sawabona-sdk-c.git
git clone https://github.com/kionowo/sawabona-sdk-cpp.git
cd sawabona-sdk-cpp
```

Cloned alone, `make` and `make test` stop at the C SDK's missing header (`sawabona.h: No such file or directory`); with the C SDK beside it but not the engine, `make test` stops at `cd: can't cd to ../sawabona`. With them elsewhere, pass `C_SDK_DIR=` and `SAWABONA_FFI_DIR=` to `make`.

## Build & test

```sh
make test     # builds the C SDK + kernel ABI, then the facade, runs its test suites
make          # build build/libsawabona_cpp.a
```

Override `C_SDK_DIR`, `SAWABONA_FFI_DIR`, `FFI_TARGET` if your checkout differs.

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

## License

Apache-2.0.
