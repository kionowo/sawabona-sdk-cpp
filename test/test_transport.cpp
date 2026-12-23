// The development loopback mode ignores a system proxy — through the C++ facade.
//
// This SDK wraps the C client, so the proxy decision is made there. The socket
// plumbing is the C suite's `transport_probe.c`, so C, C++ and Ada watch the
// same thing; what differs is only which client drives it.
#include "sawabona.hpp"

extern "C" {
#include "transport_probe.h"
}

#include <cstdio>
#include <cstdlib>
#include <string>

int main() {
    std::printf("sawabona-sdk-cpp: the loopback mode ignores a system proxy:\n");

    int listener = sawabona_probe_start_proxy();
    if (listener < 0) { std::printf("  FAIL: could not open the watched socket\n"); return 1; }

    {
        sawabona::Config cfg;
        cfg.server_url = "http://127.0.0.1:9";   // nothing answers here
        cfg.allow_insecure_http = true;
        cfg.license_key = "TRANSPORT-GUARD-KEY";
        cfg.product_slug = "demo";
        cfg.cache_dir = std::string("/tmp/sawabona-cpp-transport-cache");
        cfg.retry_attempts = 1;
        cfg.timeout_seconds = 2;
        cfg.allow_unsigned_fallback = true;
        try {
            sawabona::Client c(cfg);
            // Every outcome is fine; what is under test is where the bytes went.
            try { (void)c.validate(); } catch (const std::exception&) { }
            try { (void)c.track_usage("api_call", 1); } catch (const std::exception&) { }
        } catch (const std::exception& e) {
            std::printf("  FAIL: the client would not build: %s\n", e.what());
            return 1;
        }
    }

    char line[512];
    int reached = sawabona_probe_proxy_was_reached(listener, line, sizeof line);
    sawabona_probe_clear_proxy_env();
    int rc = std::system("rm -rf /tmp/sawabona-cpp-transport-cache");
    (void)rc;

    if (reached) {
        std::printf("  FAIL: the licence key was sent to the proxy\n        it saw: %s\n", line);
        std::printf("FAILED (1)\n");
        return 1;
    }
    std::printf("  ok: the proxy received nothing\n");
    std::printf("all passed\n");
    return 0;
}
