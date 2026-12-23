// The shared conformance vectors, run against this SDK.
//
// Every Sawabona SDK runs the same file — the engine's
// `tests/conformance/sawabona-sdk/vectors.json`. `SAWABONA_VECTORS` points at
// it for a CI job that lays the repositories out differently.
//
// The mock engine is the C SDK's `conformance_mock`, as `transplant_mock`
// already is: this SDK delegates the exchange to the C SDK, so one forked
// engine serves the C, C++ and Ada suites and each drives its OWN public
// `validate()`.
//
// Every case in the file. The binding digest is derived inside the C SDK and is
// not exported, so it is compared through what it is FOR: the engine hands back
// the vectors' own envelopes, and only the one for our key may be accepted —
// with a good cache primed, which must not be served in place of the refusal.

#include "sawabona.hpp"

extern "C" {
#include "conformance_mock.h"
}

#include <cjson/cJSON.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

int failures = 0;

std::string cacheDir() {
    char tmpl[] = "/tmp/sawabona-cpp-conformance-XXXXXX";
    const char* dir = mkdtemp(tmpl);
    if (!dir) {
        std::perror("mkdtemp");
        std::exit(1);
    }
    return dir;
}

sawabona::Client clientFor(int port, const std::string& cache) {
    sawabona::Config cfg;
    cfg.server_url = "http://127.0.0.1:" + std::to_string(port);
    cfg.allow_insecure_http = true;   // a loopback mock engine
    cfg.license_key = "CONFORMANCE";
    cfg.product_slug = "conformance";
    cfg.cache_dir = cache;
    cfg.retry_attempts = 1;
    cfg.timeout_seconds = 5;
    cfg.allow_unsigned_fallback = true;
    return sawabona::Client(cfg);
}

// The challenge says which version of the exchange is running.
//
// Two shapes are correct — answer in that version, or refuse BECAUSE of it. The
// third, answering silently in the version the client was built with, is a
// protocol upgrade reported to the customer as an invalid licence.
void proofVersionReachesTheProof(cJSON* vectors, const std::string& cache) {
    std::printf("the advertised proof version reaches the proof, or is why it refused:\n");
    cJSON* cases = cJSON_GetObjectItemCaseSensitive(vectors, "cases");
    cJSON* vector = cJSON_GetObjectItemCaseSensitive(cases, "proof_version_reaches_the_proof");
    cJSON* challenge = cJSON_GetObjectItemCaseSensitive(vector, "challenge");
    cJSON* expect = cJSON_GetObjectItemCaseSensitive(vector, "expect");
    const int advertised =
        static_cast<int>(cJSON_GetObjectItemCaseSensitive(expect, "proof_version_used")->valuedouble);

    char* challengeJson = cJSON_PrintUnformatted(challenge);
    const int port = sawabona_conformance_start(
        challengeJson, 400, "{\"message\":\"stop here\"}");
    std::free(challengeJson);
    if (port < 0) {
        failures += sawabona_conformance_check(0, "the mock engine started");
        return;
    }

    std::string refusal;
    try {
        clientFor(port, cache).validate();
    } catch (const std::exception& e) {
        refusal = e.what();
    }

    const std::string submitted = sawabona_conformance_submitted();
    const std::string wanted = "\"proof_version\":" + std::to_string(advertised);
    if (submitted.find("proof_version") != std::string::npos) {
        failures += sawabona_conformance_check(
            submitted.find(wanted) != std::string::npos,
            "the submitted proof names the advertised version");
    } else {
        const bool said = refusal.find("proof") != std::string::npos
                          || refusal.find("version") != std::string::npos
                          || refusal.find("upgrade") != std::string::npos;
        const std::string msg =
            "no proof carried the advertised version, and the refusal says why: "
            + (refusal.empty() ? std::string("(nothing)") : refusal);
        failures += sawabona_conformance_check(said, msg.c_str());
    }
    sawabona_conformance_stop();
}

// license_expired, license_revoked and license_pending_activation share HTTP
// 400 and call for three different actions. An SDK that drops the code leaves
// one sentence for all three; one that invents "unknown" gives a client a
// branch the engine never reaches.
void refusalCodeReachesThePublicError(cJSON* vectors, const std::string& cache) {
    std::printf("every engine refusal code reaches the public error:\n");
    cJSON* cases = cJSON_GetObjectItemCaseSensitive(vectors, "cases");
    cJSON* vector = cJSON_GetObjectItemCaseSensitive(
        cases, "the_engine_refusal_code_reaches_the_public_error");
    cJSON* responses = cJSON_GetObjectItemCaseSensitive(vector, "responses");
    failures += sawabona_conformance_check(cJSON_GetArraySize(responses) > 0,
                                           "the vectors carry refusal responses");

    static const char* kChallenge =
        "{\"challenge_id\":\"c\",\"seed\":1,\"ops\":[],\"proof_version\":1,"
        "\"expires_at\":\"2099-01-01T00:00:00Z\"}";

    cJSON* response = nullptr;
    cJSON_ArrayForEach(response, responses) {
        const int status =
            static_cast<int>(cJSON_GetObjectItemCaseSensitive(response, "status")->valuedouble);
        cJSON* body = cJSON_GetObjectItemCaseSensitive(response, "body");
        cJSON* expect = cJSON_GetObjectItemCaseSensitive(response, "expect");
        cJSON* wanted = cJSON_GetObjectItemCaseSensitive(expect, "reason");
        const std::string want = cJSON_IsString(wanted) ? wanted->valuestring : "";

        char* bodyJson = cJSON_PrintUnformatted(body);
        const int port = sawabona_conformance_start(kChallenge, status, bodyJson);
        std::free(bodyJson);
        if (port < 0) {
            failures += sawabona_conformance_check(0, "the mock engine started");
            continue;
        }

        std::string got;
        bool refused = false;
        std::string otherError;
        try {
            clientFor(port, cache).validate();
        } catch (const sawabona::LicenseInvalid& e) {
            refused = true;
            got = e.reason();
        } catch (const std::exception& e) {
            otherError = e.what();
        }

        std::string msg = "status " + std::to_string(status) + ": ";
        if (!refused) {
            msg += "no LicenseInvalid was thrown (" + otherError + ")";
            failures += sawabona_conformance_check(0, msg.c_str());
        } else {
            msg += "reason " + (got.empty() ? std::string("null") : got);
            failures += sawabona_conformance_check(got == want, msg.c_str());
        }
        sawabona_conformance_stop();
    }
}

// The licence-key binding. The scenario and its checks are the C suite's shared
// mock, so the C and Ada suites run exactly this; what is ours is the call —
// the facade's own validate(), and its own LicenseInvalid.
void keyBinding(const char* caseName) {
    std::printf("%s:\n", caseName);
    // Its own cache directory: the scenario primes one entry and must not meet
    // an entry an earlier case left behind.
    const std::string dir = cacheDir();
    const int port = sawabona_conformance_binding_start(caseName, dir.c_str());
    if (port >= 0) {
        sawabona::Config cfg;
        cfg.server_url = "http://127.0.0.1:" + std::to_string(port);
        cfg.allow_insecure_http = true;   // a loopback mock engine
        cfg.license_key = sawabona_conformance_binding_license_key();
        cfg.product_slug = sawabona_conformance_binding_product();
        cfg.cache_dir = dir;
        cfg.retry_attempts = 1;
        cfg.timeout_seconds = 5;
        cfg.trusted_keys[sawabona_conformance_binding_kid()] =
            sawabona_conformance_binding_pubkey();
        try {
            sawabona::Client client(cfg);
            // Once while the engine is down, once against the envelope.
            for (int call = 0; call < 2; ++call) {
                bool valid = false;
                bool refused = false;
                std::string source;
                std::string features;
                try {
                    const sawabona::Validation v = client.validate();
                    valid = v.valid;
                    source = v.source;
                    for (const auto& f : v.features) features += (features.empty() ? "" : ",") + f;
                } catch (const sawabona::LicenseInvalid&) {
                    refused = true;
                } catch (const std::exception&) {
                    // Neither valid nor refused: the checks say which was owed.
                }
                sawabona_conformance_binding_observe(valid, refused, source.c_str(),
                                                     features.c_str());
            }
        } catch (const std::exception& e) {
            const std::string msg = std::string("a client could be built (") + e.what() + ")";
            failures += sawabona_conformance_check(0, msg.c_str());
        }
    }
    failures += sawabona_conformance_binding_finish();
}

}  // namespace

int main() {
    std::printf("sawabona-sdk-cpp shared conformance vectors:\n");

    char* where = nullptr;
    char* raw = sawabona_conformance_vectors(&where);
    if (!raw) {
        // A FAILURE, not a skip: a conformance test that passes because it could
        // not find its input is the shape this replaces.
        std::fprintf(stderr,
                     "the shared conformance vectors are not at %s. They live in "
                     "the sawabona repository beside this one; set SAWABONA_VECTORS.\n",
                     where ? where : "(unknown)");
        return 1;
    }
    cJSON* vectors = cJSON_Parse(raw);
    std::free(raw);
    if (!vectors) {
        std::fprintf(stderr, "the vectors are not valid JSON\n");
        return 1;
    }

    const std::string cache = cacheDir();
    proofVersionReachesTheProof(vectors, cache);
    refusalCodeReachesThePublicError(vectors, cache);
    keyBinding(SAWABONA_CONFORMANCE_KEY_REFUSED);
    keyBinding(SAWABONA_CONFORMANCE_KEY_ACCEPTED);
    cJSON_Delete(vectors);

    if (failures) {
        std::printf("FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
