// A consumer's first program against an extracted sawabona-sdk-cpp archive.
// The release workflow builds it with the README's pkg-config and CMake
// commands, from a clean directory, and runs it.
//
// It needs no network and no licence. It checks known answers:
//   - the proof kernel's golden GPV proof, the vector the Rust, Python and
//     TypeScript SDKs pin (sawabona_proof.h, libsawabona_proof_ffi);
//   - the signed-entitlement KAT every SDK verifies, through this facade and
//     the C SDK under it (sawabona.hpp, libsawabona_cpp, libsawabona);
//   - a client for the hosted engine constructs and, with no licence cached,
//     grants nothing.
//
//   c++ -std=c++17 sawabona_smoke.cpp $(pkg-config --cflags --libs sawabona-sdk-cpp)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include <unistd.h>

#include "sawabona.hpp"
#include "sawabona_proof.h"

namespace {

const char* kKatGpvHex = "433b67c2c12e1d10ec6851de975731af7b5dd74e525c2428257b0a9ef9ddad9e";

// sawabona/docs/security/entitlement_kat.json
const char* kKatEnvelope =
    "{\"schema_version\":1,\"kid\":\"ed25519-catalog-1\","
    "\"payload_b64\":\"eyJzY2hlbWFfdmVyc2lvbiI6MSwidG9rZW5fdHlwZSI6ImVudGl0bGVtZW50X3YxIiwia2lkIjoiZWQyNTUxOS1jYXRhbG9nLTEiLCJsaWNlbnNlX2lkIjoiMTExMTExMTEtMTExMS0xMTExLTExMTEtMTExMTExMTExMTExIiwidGVuYW50X2lkIjoidGVuYW50LWFiYyIsInByb2R1Y3Rfc2x1ZyI6IndpZGdldCIsInBsYW4iOiJoYXJtb255IiwicGxhbl9uYW1lIjoiSGFybW9ueSIsImZlYXR1cmVzIjpbImhhcm1vbnkiXSwiZGV2aWNlX2hhc2giOiJkZXZpY2UtaGFzaC14eXoiLCJjaGFsbGVuZ2Vfbm9uY2UiOiJjaGFsbGVuZ2UtMTIzIiwianRpIjoianRpLTAwMDEiLCJpYXQiOjE3ODEyNTg0MDAsIm5iZiI6MTc4MTI1ODQwMCwiZXhwIjoxNzgxNDMxMjAwfQ==\","
    "\"signature\":\"DFLcY+1xz7AvafUgl4+L1b7FT4Fk4nSge4huX61HC7OTPzg9bbNIBVQiK4x2rv09KxtdHBs7ulPEQc8wAxfFBQ==\"}";
const char* kKatPubkey = "UlmFeg3G/WkRNYbN+1AuEgBda/wzJ021ciusAjNYkKE=";
const char* kKatKid = "ed25519-catalog-1";
const long kKatNow = 1781258400L + 3600;

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

// Standard base64 -> lowercase hex; empty on malformed input.
std::string b64_to_hex(const char* in) {
    static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char* d = "0123456789abcdef";
    std::string hex;
    unsigned acc = 0;
    int bits = 0;
    for (; *in && *in != '='; in++) {
        const char* p = std::strchr(a, *in);
        if (!p) return {};
        acc = ((acc << 6) | static_cast<unsigned>(p - a)) & 0xffffu;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            unsigned byte = (acc >> bits) & 0xffu;
            hex += d[byte >> 4];
            hex += d[byte & 0xf];
        }
    }
    return hex;
}

}  // namespace

int main() {
    // 1. The kernel.
    char *proof = nullptr, *gpv = nullptr, *err = nullptr;
    check(sawabona_abi_version() == 2, "kernel ABI generation 2");
    int rc = sawabona_compute_proof_v2(
        "SAW-KAT-FIXED-KEY", "kat-device-hash", "chal_kat0000000001", 7654321ULL,
        "[{\"op_type\":\"rotate\",\"params\":{\"angle\":180}}]", 1, 1, &proof, &gpv, &err);
    check(rc == SAWABONA_OK && gpv && b64_to_hex(gpv) == kKatGpvHex,
          "GPV proof matches the golden KAT vector");
    sawabona_string_free(proof);
    sawabona_string_free(gpv);
    sawabona_string_free(err);

    // 2. The facade verifies the signed-entitlement KAT.
    try {
        std::map<std::string, std::string> keys{{kKatKid, kKatPubkey}};
        std::string claims = sawabona::verify_entitlement(kKatEnvelope, keys, kKatNow);
        check(claims.find("\"plan\":\"harmony\"") != std::string::npos,
              "entitlement KAT verifies and recovers its claims");
    } catch (const sawabona::Error& e) {
        std::fprintf(stderr, "%s\n", e.what());
        check(false, "entitlement KAT verifies and recovers its claims");
    }

    // 3. A client for the hosted engine: its key is built in.
    char dir[] = "/tmp/sawabona-smoke-XXXXXX";
    if (!mkdtemp(dir)) { std::perror("mkdtemp"); return 1; }
    try {
        sawabona::Config cfg;
        cfg.server_url = "https://api.sawabona.dev";
        cfg.license_key = "saw_smoke";
        cfg.product_slug = "smoke";
        cfg.cache_dir = std::string(dir);
        sawabona::Client client(cfg);
        check(true, "a client for the hosted engine constructs");
        check(client.trusts_kid(sawabona::kHostedKid), "it trusts the hosted engine's key");
        check(!client.check_quota("api_call") && !client.has_feature("anything"),
              "with no licence cached it grants nothing");
    } catch (const sawabona::Error& e) {
        std::fprintf(stderr, "%s\n", e.what());
        check(false, "a client for the hosted engine constructs");
    }
    rmdir(dir);

    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all checks passed\n");
    return 0;
}
