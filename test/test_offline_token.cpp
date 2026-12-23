// The offline licence token through the C++ facade.
//
// 1. The engine's Known-Answer Test, READ from
//    ../sawabona/docs/security/offline_token_kat.json (argv[1]): every
//    accepted case yields its payload, every refused case throws
//    OfflineTokenRefused with its exact reason. Never transcribed; a missing
//    file fails the run.
// 2. A malformed pinned key is a caller error (Error, not a refusal).
// 3. The README (argv[2]) names every code in backticks.
#include "sawabona.hpp"

#include <cjson/cJSON.h>
#include <sodium.h>

#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {

int failures = 0;

void fail(const std::string& msg) {
    std::cerr << "FAIL: " << msg << "\n";
    failures++;
}

bool slurp(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

long long utc(const char* s) {
    std::tm tm{};
    if (std::sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2dZ", &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                    &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return -1;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    return static_cast<long long>(timegm(&tm));
}

const char* const kCodes[] = {
    sawabona::kOfflineTokenUnreadable, sawabona::kOfflineTokenUnknownKey,
    sawabona::kOfflineTokenSignatureInvalid, sawabona::kOfflineTokenUnsupported,
    sawabona::kOfflineTokenWrongProduct, sawabona::kOfflineTokenNotYetValid,
    sawabona::kOfflineTokenExpired,
};

std::string envelope_of(cJSON* c, const std::string& name) {
    cJSON* text = cJSON_GetObjectItemCaseSensitive(c, "envelope_text");
    if (cJSON_IsString(text)) return text->valuestring;
    cJSON* b64 = cJSON_GetObjectItemCaseSensitive(c, "envelope_b64");
    if (cJSON_IsString(b64)) {
        std::string in = b64->valuestring, out(in.size(), '\0');
        size_t n = 0;
        if (sodium_base642bin(reinterpret_cast<unsigned char*>(&out[0]), out.size(), in.data(),
                              in.size(), nullptr, &n, nullptr, sodium_base64_VARIANT_ORIGINAL) != 0)
            fail("KAT " + name + ": envelope_b64 is not base64");
        out.resize(n);
        return out;
    }
    char* s = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(c, "envelope"));
    std::string out = s ? s : "";
    cJSON_free(s);
    return out;
}

void compare(const std::string& name, const sawabona::OfflineLicence& got, cJSON* payload,
             const std::string& kid) {
    const std::pair<const char*, const std::string*> strs[] = {
        {"license_id", &got.license_id}, {"license_key_hash", &got.license_key_hash},
        {"tenant_id", &got.tenant_id}, {"product_slug", &got.product_slug},
        {"plan_slug", &got.plan_slug}, {"tier", &got.tier},
    };
    for (const auto& [field, value] : strs) {
        cJSON* w = cJSON_GetObjectItemCaseSensitive(payload, field);
        if (!cJSON_IsString(w) || *value != w->valuestring) fail("KAT " + name + ": " + field + " differs");
    }
    if (got.kid != kid) fail("KAT " + name + ": kid differs");
    if (got.issued_at != utc(cJSON_GetObjectItemCaseSensitive(payload, "issued_at")->valuestring))
        fail("KAT " + name + ": issued_at differs");
    if (got.expires_at != utc(cJSON_GetObjectItemCaseSensitive(payload, "expires_at")->valuestring))
        fail("KAT " + name + ": expires_at differs");

    // Absent scope is the whole product.
    cJSON* ws = cJSON_GetObjectItemCaseSensitive(payload, "scope");
    if (!ws || cJSON_IsNull(ws)) {
        if (got.scope) fail("KAT " + name + ": scope should be none");
    } else {
        std::vector<std::string> want;
        cJSON* w;
        cJSON_ArrayForEach(w, ws) want.push_back(w->valuestring);
        if (!got.scope || *got.scope != want) fail("KAT " + name + ": scope differs");
    }
    // Absent metadata is no entry.
    std::map<std::string, std::string> want_meta;
    cJSON* wm = cJSON_GetObjectItemCaseSensitive(payload, "metadata");
    if (cJSON_IsObject(wm)) {
        cJSON* e;
        cJSON_ArrayForEach(e, wm) want_meta[e->string] = e->valuestring;
    }
    if (got.metadata != want_meta) fail("KAT " + name + ": metadata differs");
    // Absent quantity is none.
    cJSON* wq = cJSON_GetObjectItemCaseSensitive(payload, "quantity");
    if (!wq || cJSON_IsNull(wq)) {
        if (got.quantity) fail("KAT " + name + ": quantity should be none");
    } else if (!got.quantity || *got.quantity != static_cast<int32_t>(wq->valuedouble)) {
        fail("KAT " + name + ": quantity differs");
    }
    cJSON* wa = cJSON_GetObjectItemCaseSensitive(payload, "max_activations");
    if (!wa || cJSON_IsNull(wa)) {
        if (got.max_activations) fail("KAT " + name + ": max_activations should be none");
    } else if (!got.max_activations || *got.max_activations != static_cast<int32_t>(wa->valuedouble)) {
        fail("KAT " + name + ": max_activations differs");
    }
}

// A key the facade does not know is skipped whatever its type: a number, an
// object and an array, nested, around the keys it does know.
void run_unknown_keys() {
    const std::string json =
        "{\"kid\":\"k\",\"future_number\":-1.5e3,"
        "\"future_object\":{\"a\":[1,{\"b\":null}],\"c\":\"d\"},"
        "\"license_id\":\"l\",\"future_array\":[1,\"x\",true,false,{},[]],"
        "\"license_key_hash\":\"h\",\"tenant_id\":\"t\",\"product_slug\":\"p\","
        "\"plan_slug\":\"p_pro\",\"tier\":\"tier2\",\"issued_at\":1,\"expires_at\":2,"
        "\"scope\":null,\"metadata\":{},\"quantity\":null,\"max_activations\":5,"
        "\"future_string\":\"s\"}";
    try {
        sawabona::OfflineLicence l = sawabona::detail::read_offline_licence(json);
        if (l.kid != "k" || l.license_id != "l" || l.tenant_id != "t" || l.tier != "tier2"
            || l.expires_at != 2 || l.quantity || l.max_activations != 5)
            fail("unknown keys: the known ones were not all read");
    } catch (const sawabona::Error& e) {
        fail(std::string("unknown keys: refused: ") + e.what());
    }
}

void run_kat(const std::string& path) {
    std::string text;
    if (!slurp(path, text)) {
        fail("the offline-token KAT " + path + " is missing. Check out kionowo/sawabona beside "
             "this repository (or set SAWABONA_FFI_DIR); this test never skips.");
        return;
    }
    cJSON* kat = cJSON_Parse(text.c_str());
    cJSON* jkid = cJSON_GetObjectItemCaseSensitive(kat, "kid");
    cJSON* jpk = cJSON_GetObjectItemCaseSensitive(kat, "pubkey_b64");
    cJSON* accepted = cJSON_GetObjectItemCaseSensitive(kat, "accepted");
    cJSON* refused = cJSON_GetObjectItemCaseSensitive(kat, "refused");
    if (!cJSON_IsString(jkid) || !cJSON_IsString(jpk) || cJSON_GetArraySize(accepted) == 0 ||
        cJSON_GetArraySize(refused) == 0) {
        fail("the KAT " + path + " lacks kid, pubkey_b64, accepted or refused");
        cJSON_Delete(kat);
        return;
    }
    const std::string kid = jkid->valuestring;
    const std::map<std::string, std::string> keys{{kid, jpk->valuestring}};

    cJSON* c;
    cJSON_ArrayForEach(c, accepted) {
        std::string name = cJSON_GetObjectItemCaseSensitive(c, "name")->valuestring;
        try {
            auto licence = sawabona::verify_offline_token(
                envelope_of(c, name), keys,
                cJSON_GetObjectItemCaseSensitive(c, "product_slug")->valuestring,
                static_cast<long long>(cJSON_GetObjectItemCaseSensitive(c, "now")->valuedouble));
            compare(name, licence, cJSON_GetObjectItemCaseSensitive(c, "payload"), kid);
        } catch (const std::exception& e) {
            fail("KAT " + name + ": want accepted, got " + e.what());
        }
    }
    cJSON_ArrayForEach(c, refused) {
        std::string name = cJSON_GetObjectItemCaseSensitive(c, "name")->valuestring;
        std::string want = cJSON_GetObjectItemCaseSensitive(c, "reason")->valuestring;
        bool known = false;
        for (const char* code : kCodes) known |= want == code;
        if (!known) fail("KAT " + name + ": reason " + want + " is not one of the seven codes");
        try {
            sawabona::verify_offline_token(
                envelope_of(c, name), keys,
                cJSON_GetObjectItemCaseSensitive(c, "product_slug")->valuestring,
                static_cast<long long>(cJSON_GetObjectItemCaseSensitive(c, "now")->valuedouble));
            fail("KAT " + name + ": want " + want + ", got accepted");
        } catch (const sawabona::OfflineTokenRefused& e) {
            if (e.reason() != want) fail("KAT " + name + ": want " + want + ", got " + e.reason());
        } catch (const std::exception& e) {
            fail("KAT " + name + ": want " + want + ", got " + e.what());
        }
    }
    std::cout << "offline-token KAT: " << cJSON_GetArraySize(accepted) << " accepted + "
              << cJSON_GetArraySize(refused) << " refused cases from " << path << "\n";
    cJSON_Delete(kat);
}

void run_caller_error() {
    try {
        sawabona::verify_offline_token("{}", {{"k", "AAAA"}}, "p", 0);
        fail("malformed_pin: want Error, got accepted");
    } catch (const sawabona::OfflineTokenRefused& e) {
        fail("malformed_pin: want Error, got the refusal " + e.reason());
    } catch (const sawabona::Error&) {
    }
}

void run_readme(const std::string& path) {
    std::string readme;
    if (!slurp(path, readme)) { fail("cannot read " + path); return; }
    for (const char* code : kCodes)
        if (readme.find(std::string("`") + code + "`") == std::string::npos)
            fail("README.md does not list `" + std::string(code) + "`");
}

}  // namespace

int main(int argc, char** argv) {
    std::string kat = argc > 1 ? argv[1] : "../sawabona/docs/security/offline_token_kat.json";
    std::string readme = argc > 2 ? argv[2] : "README.md";
    if (sodium_init() < 0) { std::cerr << "libsodium init failed\n"; return 1; }
    run_kat(kat);
    run_unknown_keys();
    run_caller_error();
    run_readme(readme);
    if (failures) { std::cerr << "test_offline_token: " << failures << " failure(s)\n"; return 1; }
    std::cout << "test_offline_token: OK\n";
    return 0;
}
