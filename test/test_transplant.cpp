// The entitlement names the licence KEY it was issued for — through the C++
// facade.
//
// An envelope taken from another customer's cache and dropped in here carries a
// real signature, this product, this machine, and a licence id copied out of the
// same file. The one thing it cannot carry is a digest of the key THIS client is
// configured with, which is what refuses it.
//
// The seeding is the C suite's transplant_mock.c, so C, C++ and Ada run the
// same scenario — the same arrangement the replay scenario already uses.
#include "sawabona.hpp"

extern "C" {
#include "transplant_mock.h"
}

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int fails = 0;

void check(bool cond, const std::string& msg) {
    if (cond) std::printf("  ok: %s\n", msg.c_str());
    else { std::printf("  FAIL: %s\n", msg.c_str()); fails++; }
}

const char* kCacheDir = "/tmp/sawabona-cpp-transplant-test-cache";
const char* kLicenceKey = "CPP-TRANSPLANT-LICENSE-KEY";
const char* kOtherKey = "SOMEBODY-ELSES-LICENSE-KEY";
const char* kProduct = "demo";

// Seed the cache with an envelope issued for `envelopeKey` (nullptr = an engine
// that does not sign the binding yet), then build a client pinned to the key
// that signed it.
sawabona::Client seeded(const char* envelopeKey) {
    char pub[128];
    if (sawabona_test_seed_transplant(kCacheDir, kLicenceKey, kProduct,
                                      envelopeKey, pub, sizeof pub) != 0) {
        std::fprintf(stderr, "could not seed the cache\n");
        std::exit(1);
    }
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

// Does the offline fallback serve this entry at all?
bool serves(sawabona::Client& c) {
    try { return c.validate().valid; } catch (const std::exception&) { return false; }
}

}  // namespace

int main() {
    std::printf("sawabona-sdk-cpp cross-licence transplant:\n");

    {
        sawabona::Client c = seeded(kOtherKey);
        check(!c.check_quota("api_call", 1), "an envelope issued for another licence key is not served");
        check(!serves(c), "an envelope issued for another licence key is not an offline fallback");
    }
    {
        sawabona::Client c = seeded(nullptr);
        check(!c.check_quota("api_call", 1), "an offline envelope with no licence-key binding is not served");
        check(!serves(c), "an offline envelope with no licence-key binding is not an offline fallback");
    }
    {
        // The control: the same envelope, issued for the key this client holds.
        sawabona::Client c = seeded(kLicenceKey);
        check(c.check_quota("api_call", 1), "control: our own entitlement IS served");
        check(serves(c), "control: our own entitlement IS an offline fallback");
    }

    std::string rm = std::string("rm -rf ") + kCacheDir;
    int rc = std::system(rm.c_str());
    (void)rc;
    if (fails) { std::printf("FAILED (%d)\n", fails); return 1; }
    std::printf("all passed\n");
    return 0;
}
