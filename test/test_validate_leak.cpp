// Every failing validation, through the C++ facade, must release what it took.
//
// The allocation at issue lives in the C SDK: `validate_online` keeps the
// challenge id alive past its request, and seven of the nine ways out of that
// function used to walk past it. This facade is a thin RAII wrapper over that
// client, so it inherits the fix — and this test is what proves the wrapper
// reaches it and adds nothing of its own on the way.
//
// The scenarios and the mock engine are the C suite's (validate_leak_mock.c),
// so the C, C++ and Ada suites run the same ones. LeakSanitizer is the verdict:
// it names the function that lost an allocation, and this binary exits non-zero
// when it does.
#include "sawabona.hpp"
#include "validate_leak_mock.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

const char *CACHE_DIR = "/tmp/sawabona-cpp-leak-test-cache";
const char *LICENSE_KEY = "TEST-LEAK-LICENSE-KEY-CPP";
const char *PRODUCT = "demo";
const char *KID = "ed25519-leak-test";
const char *PUBKEY_B64 = "UlmFeg3G/WkRNYbN+1AuEgBda/wzJ021ciusAjNYkKE=";

const int WARMUP = 2;
const int ITERATIONS = 6;

void one_validation(const std::string &url, bool pin_key) {
    sawabona::Config cfg;
    cfg.server_url = url;
    cfg.allow_insecure_http = true;  // a loopback test engine
    cfg.license_key = LICENSE_KEY;
    cfg.product_slug = PRODUCT;
    cfg.cache_dir = std::string(CACHE_DIR);
    cfg.timeout_seconds = 2;
    cfg.retry_attempts = 1;
    if (pin_key) {
        cfg.trusted_keys[KID] = PUBKEY_B64;
    } else {
        cfg.allow_unsigned_fallback = true;
    }

    try {
        sawabona::Client client(cfg);
        // Every one of these scenarios throws; the point is what is left behind.
        (void)client.validate();
    } catch (const sawabona::Error &) {
        // Expected: a refusal or an exhausted retry.
    } catch (const std::exception &) {
        // Construction refused (a posture the scenario asked for).
    }
}

}  // namespace

int main() {
    std::printf("sawabona-sdk-cpp validation leak test, under LeakSanitizer:\n");
    int fails = 0;

    for (int scenario = 0; scenario < SAWABONA_LEAK_SCENARIO_COUNT; scenario++) {
        const bool pin_key = (scenario == SAWABONA_LEAK_BAD_SIGNATURE ||
                              scenario == SAWABONA_LEAK_NO_ENTITLEMENT);
        const int port = sawabona_leakmock_start(scenario, CACHE_DIR, LICENSE_KEY, PRODUCT);
        if (port < 0) {
            std::printf("  FAIL: %s — the mock engine did not start\n",
                        sawabona_leakmock_name(scenario));
            fails++;
            continue;
        }
        const std::string url = "http://127.0.0.1:" + std::to_string(port);

        for (int i = 0; i < WARMUP; i++) one_validation(url, pin_key);
        sawabona_leakmock_mark();
        for (int i = 0; i < ITERATIONS; i++) one_validation(url, pin_key);
        sawabona_leakmock_split();
        for (int i = 0; i < ITERATIONS; i++) one_validation(url, pin_key);
        fails += sawabona_leakmock_finish(ITERATIONS);
    }

    std::string cleanup = std::string("rm -rf ") + CACHE_DIR;
    if (std::system(cleanup.c_str()) != 0) { /* nothing to remove */ }

    if (fails) { std::printf("FAILED (%d)\n", fails); return 1; }
    std::printf("all passed\n");
    return 0;
}
