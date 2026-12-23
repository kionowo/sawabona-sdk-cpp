// sawabona.hpp — C++ SDK for the Sawabona licensing platform.
//
// An idiomatic RAII facade over the verified C SDK (which in turn computes the
// geometric proof via the shared kernel's C ABI). Reusing the C client keeps the
// proof + HTTP + cache logic single-sourced — the proof is byte-identical to
// every other SDK by construction — while this header exposes std::string /
// std::optional / std::vector and exceptions instead of out-parameters.
#ifndef SAWABONA_HPP
#define SAWABONA_HPP

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace sawabona {

class Client;

// The hosted engine's trust anchor, embedded in the binary. A client whose
// server_url host is kHostedHost (exact match, case-insensitive) trusts this key
// in addition to Config::trusted_keys; for any other host nothing is added.
// Embedded rather than fetched: a licence's adversary is the machine's own user,
// who can install a CA and answer any https request, so a key fetched at run
// time anchors nothing.
//
// Canonical source: docs/hosted-trust-anchors.json in the engine repository
// (sawabona). The C SDK carries the same values (SAWABONA_HOSTED_*), and
// src/sawabona.cpp refuses to compile if the two differ.
inline constexpr const char* kHostedHost = "api.sawabona.dev";
inline constexpr const char* kHostedKid = "ed25519-catalog-1";
inline constexpr const char* kHostedAlgorithm = "Ed25519";
inline constexpr const char* kHostedPublicKeyB64 = "wgojmtGrKj6wPEg6f+edNf2Ughlc+gJ2hC0f0mi5PDo=";

// Base error for all SDK failures (transport, server, protocol).
class Error : public std::runtime_error {
public:
    explicit Error(const std::string& what) : std::runtime_error(what) {}

    // Why the cached licence files were not removed after this refusal; empty
    // when they were, or when nothing was refused. The refusal is still what is
    // thrown: a cleanup failure never replaces it. The client already grants
    // nothing from those files and will not read that cache again until an
    // online validation succeeds; they are worth reporting because another
    // process, or the next start, could still find them.
    const std::optional<std::string>& cache_cleanup_error() const noexcept {
        return cache_cleanup_error_;
    }

private:
    friend class Client;
    std::optional<std::string> cache_cleanup_error_;
};

// The license was authoritatively rejected (HTTP 400/401/403/404). Not retryable.
// Before this is thrown the client drops the licence: features first, then the
// cached token and usage spool. If a file stayed on disk, cache_cleanup_error()
// says which.
//
// `reason` carries WHICH refusal it was. The engine's five licence refusals are
// `license_expired`, `license_revoked`, `license_suspended`,
// `license_pending_activation` and `license_not_found`, and FOUR OF THEM ANSWER
// HTTP 400 — so `status` alone cannot tell "renew this licence" from
// "acknowledge the replacement key, which is one call". The code is stable and
// never reworded once published; `what()` is the sentence, for display.
//
// Empty / 0 means the refusal did not arrive in the engine's envelope. Absent,
// not unknown: nobody has named that one yet, and a fabricated code would be
// branched on.
class LicenseInvalid : public Error {
public:
    explicit LicenseInvalid(const std::string& what) : Error(what) {}

    LicenseInvalid(const std::string& what, std::string reason, long status)
        : Error(what), reason_(std::move(reason)), status_(status) {}

    // Stable machine code, for branching. Empty when absent.
    const std::string& reason() const noexcept { return reason_; }
    // HTTP status of the refusal. 0 when unknown.
    long status() const noexcept { return status_; }

private:
    std::string reason_;
    long status_ = 0;
};

// Construction options. Defaults mirror the other SDKs.
struct Config {
    std::string server_url;                 // required (trailing '/' stripped)
    std::string license_key;                // required
    std::string product_slug;               // required
    std::optional<std::string> cache_dir;   // default $HOME/.sawabona_license_cache
    int offline_grace_hours = 72;
    int retry_attempts = 3;
    int timeout_seconds = 10;
    // Pinned {kid -> base64 Ed25519 public key} trust anchors for verifying the
    // signed entitlement. Pin current + next for rotation; embed them in the
    // build, never fetch them at run time. Not needed for the hosted engine:
    // for kHostedHost the client already trusts kHostedKid, and pins are merged
    // with it. A self-hosted engine publishes its key at
    // GET /api/v1/catalog/public-key.
    //
    // Signed entitlements are required by default: an answer with no signed
    // entitlement, or one that does not verify, throws LicenseInvalid, and a
    // client with no trust anchor (not the hosted engine, nothing pinned) is
    // refused at construction unless allow_unsigned_fallback is set.
    std::map<std::string, std::string> trusted_keys;
    // Development-only: accept an online answer with no signed entitlement
    // (its JWT claims are read, trusting TLS alone), and build a client with
    // no trust anchor. Never serves an unsigned offline cache. Default false.
    // Construction refuses it when SAWABONA_ENVIRONMENT is production, prod or
    // staging.
    bool allow_unsigned_fallback = false;
    // Development-only: accept an "http://" server_url. Loopback addresses ONLY,
    // and construction refuses it when SAWABONA_ENVIRONMENT is production, prod
    // or staging. Without it an "http://" URL is refused — the licence key
    // travels in the request body of every challenge and validate, so plain
    // HTTP hands it to anyone on the path.
    bool allow_insecure_http = false;
};

struct Validation {
    bool valid = false;
    std::string status;                     // "success" | "cache_fallback"
    std::string token;                      // JWT
    std::vector<std::string> features;      // from the verified signed entitlement
    std::string source;                     // "online" | "cache_fallback"
    // The product's plan SLUG ("app_pro"). Not the level: see `tier`.
    std::optional<std::string> plan;
    // Commercial LEVEL ("tier0".."tier3"). Every product's plan at a given
    // rank shares one tier, so the level alone cannot identify a plan.
    // nullopt means UNKNOWN, never a level inferred from the slug.
    std::optional<std::string> tier;
    std::optional<std::string> plan_name;
    std::optional<long> device_count;
    std::optional<long> device_limit;

    bool has_feature(const std::string& f) const {
        for (const auto& x : features) if (x == f) return true;
        return false;
    }
};

struct Usage {
    std::string status;                     // "ok" | "offline" | server status
    std::string message;
    std::optional<long> current_usage;
    std::optional<long> usage_limit;
    bool offline() const { return status == "offline"; }
};

class Client {
public:
    // Throws Error when the C SDK refuses the configuration: a server URL the
    // licence key must not be sent to, a client with no trust anchor and no
    // development opt-in, or a development opt-in while SAWABONA_ENVIRONMENT
    // (trimmed, any case) is production, prod or staging — the only variable
    // read for it.
    explicit Client(const Config& cfg);
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    Client(Client&& o) noexcept : c_(o.c_) { o.c_ = nullptr; }
    Client& operator=(Client&& o) noexcept;

    // Online-first validation. Throws LicenseInvalid on 400/401/403/404, Error on
    // exhausted retries with no usable cache. After a refusal — a server denial
    // or a cached entitlement the SDK will not serve — has_feature() is false
    // and this client reads no cache until an online validation succeeds.
    Validation validate();

    // Track a usage event. On transport failure the delta is recorded locally
    // and the returned Usage has status() == "offline".
    Usage track_usage(const std::string& event_type, long quantity = 1,
                      const std::optional<std::string>& metadata_json = std::nullopt);

    // Optimistic local pre-check, not the engine's answer: the signed monthly
    // limit against the usage this client buffered offline and has not sent
    // yet. It does not see what the engine already counted this period, so it
    // can say true to an event the engine then refuses on track_usage with
    // quota_exhausted, which is the decision. Use it to skip work that is
    // certainly over the limit, never to prove there is room.
    bool check_quota(const std::string& event_type, long quantity = 1);

    // True if the last successful validation granted `feature`.
    bool has_feature(const std::string& feature);

    // True when the client verifies entitlements signed under `kid`: a pinned
    // key, or kHostedKid for the hosted engine.
    bool trusts_kid(const std::string& kid) const;

    // Drop the licence: the held features first, then the cached token and
    // usage spool on disk. The cache stays unusable to this client until an
    // online validation succeeds. Throws Error (with cache_cleanup_error set)
    // when a file could not be removed — the licence is dropped either way.
    void invalidate_cache();

private:
    // Attach the C client's cleanup failure, if any, to a refusal about to be
    // thrown.
    template <class E> E with_cleanup(E e) const;

    void* c_;  // sawabona_client*
};

// Verify an Ed25519 signed-entitlement envelope (JSON) against pinned public
// keys ({kid -> base64 32-byte key}). Returns the verified claims as a JSON
// string on success; throws LicenseInvalid on ANY failure (bad signature,
// unknown kid, expired, schema/kid/token_type mismatch, malformed). `now_unix`
// is unix seconds; the call enforces the nbf/exp window. The Client applies
// this automatically with its trust anchors — this free function is for
// standalone verification (e.g. of a cached or out-of-band envelope).
std::string verify_entitlement(const std::string& envelope_json,
                               const std::map<std::string, std::string>& trusted_keys,
                               long long now_unix);

// ---- Offline licence token (no network) -----------------------------------
//
// A machine with no network gets its licence as a file: the offline token the
// engine issues to POST /api/v1/licenses/{id}/offline-token (the vendor's
// operator) or POST /api/v1/licenses/self/offline-token (the holder, where the
// plan allows). verify_offline_token reads it with nothing but the bytes, the
// pinned keys and the clock: no Client, no connection. It runs the C SDK's
// sawabona_verify_offline_token, so the checks, their order and the codes are
// every other Sawabona SDK's — every SDK is held to the engine's
// Known-Answer Test, sawabona/docs/security/offline_token_kat.json.

// The stable refusal codes, in the order the checks run. Never reworded.
inline constexpr const char* kOfflineTokenUnreadable = "offline_token_unreadable";
inline constexpr const char* kOfflineTokenUnknownKey = "offline_token_unknown_key";
inline constexpr const char* kOfflineTokenSignatureInvalid = "offline_token_signature_invalid";
inline constexpr const char* kOfflineTokenUnsupported = "offline_token_unsupported";
inline constexpr const char* kOfflineTokenWrongProduct = "offline_token_wrong_product";
inline constexpr const char* kOfflineTokenNotYetValid = "offline_token_not_yet_valid";
inline constexpr const char* kOfflineTokenExpired = "offline_token_expired";

// A refused offline token. reason() is one of the seven codes above, for
// branching; what() is the sentence, for display.
class OfflineTokenRefused : public Error {
public:
    OfflineTokenRefused(const std::string& what, std::string reason)
        : Error(what), reason_(std::move(reason)) {}
    const std::string& reason() const noexcept { return reason_; }

private:
    std::string reason_;
};

// The verified payload. Times are unix seconds.
struct OfflineLicence {
    std::string kid;                 // the key that signed it
    std::string license_id;
    std::string license_key_hash;    // SHA-256 hex of the licence key
    std::string tenant_id;
    std::string product_slug;
    std::string plan_slug;
    std::string tier;
    long long issued_at = 0;
    long long expires_at = 0;
    // What of the product the licence covers, in the vendor's words. nullopt
    // means all of it; the product decides what a word opens.
    std::optional<std::vector<std::string>> scope;
    // The vendor's own entries. Empty when the token carries none.
    std::map<std::string, std::string> metadata;
    // How many of the product the licence counts (seats, machines), at least
    // 1. nullopt when it counts none.
    std::optional<int32_t> quantity;
    // How many machines the licence may run on: the engine's "Max
    // activations", signed for a licence that counts machines, at least 1.
    // nullopt when the token states no ceiling, as every token issued before
    // the field did. The SDK counts nothing against it; the product does.
    std::optional<int32_t> max_activations;
};

namespace detail {
// Read the licence object sawabona_verify_offline_token writes. Public only so
// it can be tested: a key it does not know is skipped whatever its type, so a
// C library that adds a key never breaks this facade.
OfflineLicence read_offline_licence(const std::string& licence_json);
}  // namespace detail

// Verify an offline token and return its payload.
//
// `envelope` is the file's bytes. `trusted_keys` is {kid -> base64 32-byte
// Ed25519 key}, passed in code: never read it from a file or the environment
// the holder controls, and never fetch it, because a key the program obtains
// at run time is no anchor on a machine its holder owns. `product_slug` is the
// product this build is; `now_unix` the current time, unix seconds.
//
// Throws OfflineTokenRefused with the first check that fails. Throws Error for
// a caller mistake, before any token is read: a pinned key that is not 32
// bytes of base64.
OfflineLicence verify_offline_token(const std::string& envelope,
                                    const std::map<std::string, std::string>& trusted_keys,
                                    const std::string& product_slug,
                                    long long now_unix);

}  // namespace sawabona

#endif  // SAWABONA_HPP
