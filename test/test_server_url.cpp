// The server URL must protect the licence key — through the C++ facade.
//
// This SDK wraps the C client, so what decides where the key may go is that
// implementation and libcurl's URL parser inside it. The table is the C suite's
// `server_url_cases.c`, so the C, C++ and Ada suites run exactly the same one:
// a case added there is a case added here.
#include "sawabona.hpp"

extern "C" {
#include "server_url_cases.h"
}

#include <cstdio>
#include <cstring>
#include <string>

namespace {

int fails = 0;

void check(bool cond, const std::string& msg) {
    if (cond) std::printf("  ok: %s\n", msg.c_str());
    else { std::printf("  FAIL: %s\n", msg.c_str()); fails++; }
}

// The refusal, or an empty string when the client built.
std::string refusal_for(const char* url, bool allow_insecure_http) {
    sawabona::Config cfg;
    cfg.server_url = url;
    cfg.license_key = "SERVER-URL-TEST-KEY";
    cfg.product_slug = "demo";
    cfg.cache_dir = std::string("/tmp/sawabona-cpp-server-url-test-cache");
    cfg.allow_unsigned_fallback = true;   // not what is under test here
    cfg.allow_insecure_http = allow_insecure_http;
    try {
        sawabona::Client c(cfg);
        return "";
    } catch (const std::exception& e) {
        std::string msg = e.what();
        return msg.empty() ? "(refused with no message)" : msg;
    }
}

}  // namespace

int main() {
    std::printf("sawabona-sdk-cpp: the server URL must protect the licence key:\n");

    size_t n = 0;
    const sawabona_url_case* cases = sawabona_url_cases(&n);
    for (size_t i = 0; i < n; i++) {
        std::string msg = std::string(cases[i].what) + " (" + cases[i].url + ")";
        std::string refusal = refusal_for(cases[i].url, cases[i].allow_insecure_http != 0);
        if (cases[i].must_be_refused)
            check(refusal.find(cases[i].why) != std::string::npos, msg);
        else
            check(refusal.empty(), msg);
    }

    int rc = std::system("rm -rf /tmp/sawabona-cpp-server-url-test-cache");
    (void)rc;
    if (fails) { std::printf("FAILED (%d)\n", fails); return 1; }
    std::printf("all passed\n");
    return 0;
}
