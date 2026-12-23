// A refusal drops the licence, and its cleanup failure travels with it —
// through the C++ facade.
//
// The behaviour lives in the C client; this checks the facade carries it:
// invalidate_cache() throws when files stay on disk (after the licence is
// gone), a refusal thrown by validate() names the cleanup failure beside it,
// and a client that refused its cache does not serve it again offline.
//
// The seeding is the C suite's transplant_mock.c, as in test_transplant.
#include "sawabona.hpp"

extern "C" {
#include "transplant_mock.h"
}

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

namespace {

int fails = 0;

void check(bool cond, const std::string& msg) {
    if (cond) std::printf("  ok: %s\n", msg.c_str());
    else { std::printf("  FAIL: %s\n", msg.c_str()); fails++; }
}

const char* kCacheDir = "/tmp/sawabona-cpp-revocation-test-cache";
const char* kLicenceKey = "CPP-REVOCATION-LICENSE-KEY";
const char* kOtherKey = "SOMEBODY-ELSES-LICENSE-KEY";
const char* kProduct = "demo";

// Seed an envelope issued for `envelopeKey`; returns the public key to pin.
std::string seed(const char* envelopeKey) {
    char pub[128];
    if (sawabona_test_seed_transplant(kCacheDir, kLicenceKey, kProduct,
                                      envelopeKey, pub, sizeof pub) != 0) {
        std::fprintf(stderr, "could not seed the cache\n");
        std::exit(1);
    }
    return pub;
}

sawabona::Client client(const std::string& pub) {
    sawabona::Config cfg;
    cfg.server_url = "http://127.0.0.1:9";  // nothing answers: the cache decides
    cfg.allow_insecure_http = true;
    cfg.license_key = kLicenceKey;
    cfg.product_slug = kProduct;
    cfg.cache_dir = std::string(kCacheDir);
    cfg.retry_attempts = 1;
    cfg.timeout_seconds = 2;
    cfg.trusted_keys[SAWABONA_TRANSPLANT_KID] = pub;
    return sawabona::Client(cfg);
}

bool serves(sawabona::Client& c) {
    try { return c.validate().valid; } catch (const std::exception&) { return false; }
}

// A non-empty directory where the usage spool belongs: remove(3) refuses it.
// Named after the seeded entry: license_<hash>.json -> license_<hash>.usage.json.
void block_spool() {
    std::string dir = kCacheDir;
    std::string cmd = "cd " + dir + " && f=$(ls license_*.json | head -1) && "
                      "d=${f%.json}.usage.json && mkdir -p \"$d\" && touch \"$d/keep\"";
    if (std::system(cmd.c_str()) != 0) {
        std::fprintf(stderr, "could not block the spool\n");
        std::exit(1);
    }
}

void reset() {
    std::string cmd = std::string("rm -rf ") + kCacheDir;
    int r = std::system(cmd.c_str());
    (void)r;
    mkdir(kCacheDir, 0700);
}

}  // namespace

int main() {
    std::printf("sawabona-sdk-cpp revocation through the facade:\n");

    // 1) invalidate_cache() that cannot remove the files: throws, licence gone.
    reset();
    std::string pub = seed(kLicenceKey);
    auto c = client(pub);
    check(serves(c), "the cached entitlement is served offline");
    block_spool();
    bool threw = false;
    std::string cleanup;
    try {
        c.invalidate_cache();
    } catch (const sawabona::Error& e) {
        threw = true;
        cleanup = e.cache_cleanup_error().value_or("");
    }
    check(threw, "invalidate_cache() reports the file it could not remove");
    check(!cleanup.empty(), "and says which: " + cleanup);
    check(c.check_quota("api_call", 1) == false, "check_quota reads nothing after the refusal");

    // 2) The same client does not serve a cache it refused, even a good one.
    seed(kLicenceKey);
    check(!serves(c), "a refused cache is not served again offline");

    // 3) A refusal thrown by validate() carries the cleanup failure.
    auto fresh = client(seed(kOtherKey));  // an envelope for another licence
    bool refused = false;
    std::string carried;
    try {
        fresh.validate();
    } catch (const sawabona::Error& e) {
        refused = true;
        carried = e.cache_cleanup_error().value_or("");
    }
    check(refused, "an entitlement for another licence is refused");
    check(!carried.empty(), "the refusal carries the cleanup failure: " + carried);

    reset();
    if (fails) { std::printf("FAILED (%d)\n", fails); return 1; }
    std::printf("all passed\n");
    return 0;
}
