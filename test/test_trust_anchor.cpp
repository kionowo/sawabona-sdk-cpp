// The trust anchors and the production posture, through the facade.
//
//  - The hosted engine's key is embedded and trusted for kHostedHost only
//    (exact, case-insensitive); a pin is merged with it.
//  - Signed entitlements are required by default: a client with no trust
//    anchor throws at construction, saying how to fix it, unless the
//    development opt-in is set.
//  - Every development opt-in is refused when SAWABONA_ENVIRONMENT is
//    production, prod or staging; ENVIRONMENT means nothing.
//
// Nothing here makes a request: construction is what is under test.
#include "sawabona.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

static int fails = 0;
static void check(bool ok, const std::string& msg) {
    if (ok) std::printf("  ok: %s\n", msg.c_str());
    else { std::printf("  FAIL: %s\n", msg.c_str()); fails++; }
}

static const char* OTHER_KID = "ed25519-self-hosted-1";
static const char* OTHER_KEY = "UlmFeg3G/WkRNYbN+1AuEgBda/wzJ021ciusAjNYkKE=";

static sawabona::Config config_for(const std::string& url) {
    sawabona::Config cfg;
    cfg.server_url = url;
    cfg.license_key = "TRUST-ANCHOR-TEST-KEY";
    cfg.product_slug = "demo";
    cfg.cache_dir = std::string("/tmp/sawabona-cpp-trust-anchor-test-cache");
    return cfg;
}

// The refusal, or nullopt when the client was built.
static std::optional<std::string> refusal(const sawabona::Config& cfg) {
    try {
        sawabona::Client c(cfg);
        return std::nullopt;
    } catch (const sawabona::Error& e) {
        return std::string(e.what());
    }
}

static bool says(const std::optional<std::string>& r, const char* needle) {
    return r && r->find(needle) != std::string::npos;
}

static void test_constants() {
    check(std::strcmp(sawabona::kHostedHost, "api.sawabona.dev") == 0, "the hosted host is api.sawabona.dev");
    check(std::strcmp(sawabona::kHostedKid, "ed25519-catalog-1") == 0, "the hosted kid is ed25519-catalog-1");
    check(std::strcmp(sawabona::kHostedPublicKeyB64, "wgojmtGrKj6wPEg6f+edNf2Ughlc+gJ2hC0f0mi5PDo=") == 0,
          "the hosted key is the canonical one");
}

static void test_hosted_anchor() {
    for (const char* url : {"https://api.sawabona.dev", "https://API.Sawabona.DEV/",
                            "https://api.sawabona.dev:443/engine"}) {
        try {
            sawabona::Client c(config_for(url));
            check(c.trusts_kid(sawabona::kHostedKid),
                  std::string("the hosted engine needs no pin and trusts its kid: ") + url);
        } catch (const sawabona::Error& e) {
            check(false, std::string("the hosted engine was refused: ") + url + ": " + e.what());
        }
    }
    for (const char* url : {"https://license.example.com", "https://api.sawabona.dev.evil.example",
                            "https://sawabona.dev", "https://eu.api.sawabona.dev"}) {
        auto cfg = config_for(url);
        cfg.trusted_keys[OTHER_KID] = OTHER_KEY;
        try {
            sawabona::Client c(cfg);
            check(c.trusts_kid(OTHER_KID) && !c.trusts_kid(sawabona::kHostedKid),
                  std::string("another host gets the pin and not the hosted key: ") + url);
        } catch (const sawabona::Error& e) {
            check(false, std::string("a pinned client was refused: ") + url + ": " + e.what());
        }
    }
    auto merged = config_for("https://api.sawabona.dev");
    merged.trusted_keys[OTHER_KID] = OTHER_KEY;
    sawabona::Client c(merged);
    check(c.trusts_kid(sawabona::kHostedKid) && c.trusts_kid(OTHER_KID),
          "a pin is merged with the hosted anchor");
}

static void test_strict_without_anchor() {
    auto r = refusal(config_for("https://license.example.com"));
    check(says(r, "no trust anchor"), "no anchor and no opt-in is refused");
    check(says(r, "trusted_kids") && says(r, "allow_unsigned_fallback"),
          "the refusal says how to fix it");

    auto fallback = config_for("https://license.example.com");
    fallback.allow_unsigned_fallback = true;
    check(!refusal(fallback), "allow_unsigned_fallback builds without an anchor outside production");

    auto http = config_for("http://127.0.0.1:8080");
    http.trusted_keys[OTHER_KID] = OTHER_KEY;
    http.allow_insecure_http = true;
    check(!refusal(http), "allow_insecure_http builds outside production");
}

static void test_production() {
    for (const char* value : {"production", "prod", "staging", "Staging", "  PRODUCTION \t"}) {
        setenv("SAWABONA_ENVIRONMENT", value, 1);
        const std::string where = std::string(" with SAWABONA_ENVIRONMENT='") + value + "'";

        auto fallback = config_for("https://license.example.com");
        fallback.trusted_keys[OTHER_KID] = OTHER_KEY;
        fallback.allow_unsigned_fallback = true;
        auto r = refusal(fallback);
        check(says(r, "development-only") && says(r, "allow_unsigned_fallback"),
              "allow_unsigned_fallback is refused" + where);

        auto http = config_for("http://127.0.0.1:8080");
        http.trusted_keys[OTHER_KID] = OTHER_KEY;
        http.allow_insecure_http = true;
        check(says(refusal(http), "development-only"), "allow_insecure_http is refused" + where);

        check(!refusal(config_for("https://api.sawabona.dev")),
              "a strict hosted client builds" + where);
        auto pinned = config_for("https://license.example.com");
        pinned.trusted_keys[OTHER_KID] = OTHER_KEY;
        check(!refusal(pinned), "a strict pinned client builds" + where);
    }
    unsetenv("SAWABONA_ENVIRONMENT");

    struct { const char* name; const char* value; } not_production[] = {
        {"ENVIRONMENT", "production"},
        {"SAWABONA_ENVIRONMENT", ""},
        {"SAWABONA_ENVIRONMENT", "   "},
        {"SAWABONA_ENVIRONMENT", "development"},
    };
    for (const auto& v : not_production) {
        setenv(v.name, v.value, 1);
        auto fallback = config_for("https://license.example.com");
        fallback.allow_unsigned_fallback = true;
        auto http = config_for("http://127.0.0.1:8080");
        http.trusted_keys[OTHER_KID] = OTHER_KEY;
        http.allow_insecure_http = true;
        check(!refusal(fallback) && !refusal(http),
              std::string(v.name) + "='" + v.value + "' is not production: the opt-ins build");
        unsetenv(v.name);
    }
}

int main() {
    unsetenv("SAWABONA_ENVIRONMENT");
    unsetenv("ENVIRONMENT");
    std::printf("sawabona-sdk-cpp: trust anchors and the production posture:\n");
    test_constants();
    test_hosted_anchor();
    test_strict_without_anchor();
    test_production();
    int rc = std::system("rm -rf /tmp/sawabona-cpp-trust-anchor-test-cache");
    (void)rc;
    if (fails) { std::printf("FAILED (%d)\n", fails); return 1; }
    std::printf("all passed\n");
    return 0;
}
