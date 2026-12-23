// Verifiable offline tests for the C++ SDK:
//  - KAT: proof through the kernel C ABI matches the shared golden GPV vector;
//  - the idiomatic Client constructs offline, local-only paths behave, and
//    bad config throws sawabona::Error.
#include "sawabona.hpp"

extern "C" {
#include "sawabona_proof.h"
}

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

static const char* EXPECTED_KAT_GPV_HEX =
    "433b67c2c12e1d10ec6851de975731af7b5dd74e525c2428257b0a9ef9ddad9e";

static std::string b64hex(const char* b64) {
    int t[256];
    for (int i = 0; i < 256; i++) t[i] = -1;
    const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; i++) t[(unsigned char)a[i]] = i;
    std::string raw;
    int acc = 0, bits = 0;
    for (const char* p = b64; *p; ++p) {
        if (*p == '=') break;
        int v = t[(unsigned char)*p];
        if (v < 0) continue;
        acc = (acc << 6) | v; bits += 6;
        if (bits >= 8) { bits -= 8; raw.push_back((char)((acc >> bits) & 0xff)); }
    }
    static const char* H = "0123456789abcdef";
    std::string hex;
    for (unsigned char ch : raw) { hex.push_back(H[ch >> 4]); hex.push_back(H[ch & 0xf]); }
    return hex;
}

static int test_kat() {
    char *proof = nullptr, *gpv = nullptr, *err = nullptr;
    // No target_set argument: the kernel derives the figure family from the
    // bootstrap secret. The golden vector is unchanged and that is coincidence
    // — these inputs derive `geometric_forms`, one family in three, which is
    // exactly what the removed argument used to name.
    int rc = sawabona_compute_proof_v2(
        "SAW-KAT-FIXED-KEY", "kat-device-hash", "chal_kat0000000001",
        7654321ULL, "[{\"op_type\":\"rotate\",\"params\":{\"angle\":180}}]",
        1, 1, &proof, &gpv, &err);
    if (rc != SAWABONA_OK) { fprintf(stderr, "compute failed: %s\n", err ? err : "?"); return 1; }
    std::string hex = b64hex(gpv);
    sawabona_string_free(proof); sawabona_string_free(gpv); sawabona_string_free(err);
    if (hex != EXPECTED_KAT_GPV_HEX) {
        fprintf(stderr, "KAT mismatch:\n got %s\n exp %s\n", hex.c_str(), EXPECTED_KAT_GPV_HEX);
        return 1;
    }
    printf("  ok: KAT GPV proof matches golden vector\n");
    return 0;
}

static int test_client_offline() {
    sawabona::Config cfg;
    cfg.server_url = "http://localhost:9/";
    cfg.allow_insecure_http = true;  // a loopback test engine
    cfg.allow_unsigned_fallback = true;  // and no trust anchor for it
    cfg.license_key = "TEST-LICENSE-KEY";
    cfg.product_slug = "demo";
    cfg.cache_dir = std::string("/tmp/sawabona-cpp-sdk-test-cache");

    sawabona::Client c(cfg);
    assert(!c.check_quota("api_call", 1));   // no cache → denied
    assert(!c.has_feature("anything"));

    bool threw = false;
    try {
        sawabona::Config bad;  // empty required fields
        sawabona::Client bc(bad);
        (void)bc;
    } catch (const sawabona::Error&) { threw = true; }
    assert(threw);

    printf("  ok: Client constructs offline; bad config throws; local paths behave\n");
    return 0;
}

// Signed entitlement KAT (cross-impl parity anchor) — same envelope + public
// key the engine and every other SDK verify
// (see ../sawabona/docs/security/entitlement_kat.json).
static const char* KAT_ENVELOPE =
    "{\"schema_version\":1,\"kid\":\"ed25519-catalog-1\","
    "\"payload_b64\":\"eyJzY2hlbWFfdmVyc2lvbiI6MSwidG9rZW5fdHlwZSI6ImVudGl0bGVtZW50X3YxIiwia2lkIjoiZWQyNTUxOS1jYXRhbG9nLTEiLCJsaWNlbnNlX2lkIjoiMTExMTExMTEtMTExMS0xMTExLTExMTEtMTExMTExMTExMTExIiwidGVuYW50X2lkIjoidGVuYW50LWFiYyIsInByb2R1Y3Rfc2x1ZyI6IndpZGdldCIsInBsYW4iOiJoYXJtb255IiwicGxhbl9uYW1lIjoiSGFybW9ueSIsImZlYXR1cmVzIjpbImhhcm1vbnkiXSwiZGV2aWNlX2hhc2giOiJkZXZpY2UtaGFzaC14eXoiLCJjaGFsbGVuZ2Vfbm9uY2UiOiJjaGFsbGVuZ2UtMTIzIiwianRpIjoianRpLTAwMDEiLCJpYXQiOjE3ODEyNTg0MDAsIm5iZiI6MTc4MTI1ODQwMCwiZXhwIjoxNzgxNDMxMjAwfQ==\","
    "\"signature\":\"DFLcY+1xz7AvafUgl4+L1b7FT4Fk4nSge4huX61HC7OTPzg9bbNIBVQiK4x2rv09KxtdHBs7ulPEQc8wAxfFBQ==\"}";
static const char* KAT_PUBKEY = "UlmFeg3G/WkRNYbN+1AuEgBda/wzJ021ciusAjNYkKE=";
static const char* KAT_KID = "ed25519-catalog-1";
static const long long KAT_IAT = 1781258400LL, KAT_EXP = 1781431200LL, KAT_NOW = KAT_IAT + 3600;

static bool denied(const std::string& env,
                   const std::map<std::string, std::string>& keys, long long now) {
    try { sawabona::verify_entitlement(env, keys, now); return false; }
    catch (const sawabona::LicenseInvalid&) { return true; }
}

static int test_entitlement_kat() {
    int fails = 0;
    std::map<std::string, std::string> keys{{KAT_KID, KAT_PUBKEY}};

    std::string claims = sawabona::verify_entitlement(KAT_ENVELOPE, keys, KAT_NOW);
    if (claims.find("11111111-1111-1111-1111-111111111111") == std::string::npos
        || claims.find("\"plan\":\"harmony\"") == std::string::npos
        || claims.find("device-hash-xyz") == std::string::npos) {
        fprintf(stderr, "entitlement KAT claims unexpected: %s\n", claims.c_str()); fails++;
    } else printf("  ok: entitlement KAT verifies and recovers claims\n");

    auto expect_deny = [&](bool ok, const char* name) {
        if (ok) printf("  ok: %s\n", name);
        else { fprintf(stderr, "NOT denied: %s\n", name); fails++; }
    };
    expect_deny(denied(KAT_ENVELOPE, {{KAT_KID, "iojj3XQJ8ZX9UtstPLpdcspnCb8dlBIb83SIAbQPb1w="}}, KAT_NOW), "wrong key denied");
    expect_deny(denied(KAT_ENVELOPE, {{"other-kid", KAT_PUBKEY}}, KAT_NOW), "unknown kid denied");
    expect_deny(denied(KAT_ENVELOPE, {}, KAT_NOW), "empty keyset denied");
    expect_deny(denied(KAT_ENVELOPE, keys, KAT_EXP + 1), "expired denied");
    expect_deny(denied(KAT_ENVELOPE, keys, KAT_IAT - 1), "not-yet-valid denied");

    std::string tampered = KAT_ENVELOPE;
    auto pos = tampered.find("eyJ");
    if (pos != std::string::npos) tampered[pos + 10] = (tampered[pos + 10] == 'B') ? 'A' : 'B';
    expect_deny(denied(tampered, keys, KAT_NOW), "tampered payload denied");

    return fails;
}

int main() {
    printf("sawabona-sdk-cpp tests:\n");
    int fails = test_kat() + test_entitlement_kat() + test_client_offline();
    if (fails) { printf("FAILED (%d)\n", fails); return 1; }
    printf("all passed\n");
    return 0;
}
