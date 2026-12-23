// C++ facade implementation — wraps the C SDK (sawabona.h).
#include "sawabona.hpp"
#include <string_view>

extern "C" {
#include "sawabona.h"
}

namespace sawabona {

namespace {
constexpr bool same(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
}  // namespace

// One anchor, two spellings: the facade's constants and the C SDK's macros
// must name the same host and key, or this does not compile.
static_assert(same(kHostedHost, SAWABONA_HOSTED_HOST), "kHostedHost drifted from the C SDK");
static_assert(same(kHostedKid, SAWABONA_HOSTED_KID), "kHostedKid drifted from the C SDK");
static_assert(same(kHostedAlgorithm, SAWABONA_HOSTED_ALGORITHM),
              "kHostedAlgorithm drifted from the C SDK");
static_assert(same(kHostedPublicKeyB64, SAWABONA_HOSTED_PUBLIC_KEY_B64),
              "kHostedPublicKeyB64 drifted from the C SDK");

static std::string take(char*& s) {
    std::string out = s ? s : "";
    if (s) { sawabona_free_string(s); s = nullptr; }
    return out;
}

Client::Client(const Config& cfg) : c_(nullptr) {
    sawabona_config cc{};
    cc.server_url = cfg.server_url.c_str();
    cc.license_key = cfg.license_key.c_str();
    cc.product_slug = cfg.product_slug.c_str();
    cc.cache_dir = cfg.cache_dir ? cfg.cache_dir->c_str() : nullptr;
    cc.offline_grace_hours = cfg.offline_grace_hours;
    cc.retry_attempts = cfg.retry_attempts;
    cc.timeout_seconds = cfg.timeout_seconds;

    // Map the pinned trust anchors into parallel C arrays. The C client
    // deep-copies them, so these temporaries only need to outlive the
    // sawabona_client_new call below.
    std::vector<const char*> kids, keys;
    kids.reserve(cfg.trusted_keys.size());
    keys.reserve(cfg.trusted_keys.size());
    for (const auto& kv : cfg.trusted_keys) {
        kids.push_back(kv.first.c_str());
        keys.push_back(kv.second.c_str());
    }
    cc.trusted_kids = kids.empty() ? nullptr : kids.data();
    cc.trusted_pubkeys_b64 = keys.empty() ? nullptr : keys.data();
    cc.trusted_keys_count = kids.size();
    cc.allow_unsigned_fallback = cfg.allow_unsigned_fallback ? 1 : 0;
    cc.allow_insecure_http = cfg.allow_insecure_http ? 1 : 0;

    char* err = nullptr;
    c_ = sawabona_client_new(&cc, &err);
    if (!c_) {
        std::string msg = take(err);
        throw Error(msg.empty() ? "client construction failed" : msg);
    }
}

Client::~Client() {
    if (c_) sawabona_client_free(static_cast<sawabona_client*>(c_));
}

Client& Client::operator=(Client&& o) noexcept {
    if (this != &o) {
        if (c_) sawabona_client_free(static_cast<sawabona_client*>(c_));
        c_ = o.c_;
        o.c_ = nullptr;
    }
    return *this;
}

template <class E> E Client::with_cleanup(E e) const {
    const char* cleanup = sawabona_cache_cleanup_error(static_cast<const sawabona_client*>(c_));
    if (cleanup) e.cache_cleanup_error_ = std::string(cleanup);
    return e;
}

Validation Client::validate() {
    sawabona_validation v{};
    char* err = nullptr;
    int rc = sawabona_validate(static_cast<sawabona_client*>(c_), &v, &err);
    if (rc == SAWABONA_SDK_ERR_INVALID) {
        std::string msg = take(err);
        // Read BEFORE the free: sawabona_validation_free zeroes the struct.
        std::string reason = v.refusal_reason ? v.refusal_reason : "";
        long refusal_status = v.refusal_status;
        sawabona_validation_free(&v);
        throw with_cleanup(LicenseInvalid(msg, std::move(reason), refusal_status));
    }
    if (rc != SAWABONA_SDK_OK) {
        std::string msg = take(err);
        sawabona_validation_free(&v);
        throw with_cleanup(Error(msg.empty() ? "validation failed" : msg));
    }
    take(err);

    Validation out;
    out.valid = v.valid != 0;
    out.status = v.status ? v.status : "";
    out.token = v.token ? v.token : "";
    out.source = v.source ? v.source : "";
    for (size_t i = 0; i < v.features_len; i++)
        if (v.features[i]) out.features.emplace_back(v.features[i]);
    if (v.plan) out.plan = v.plan;
    if (v.tier) out.tier = v.tier;
    if (v.plan_name) out.plan_name = v.plan_name;
    if (v.device_count >= 0) out.device_count = v.device_count;
    if (v.device_limit >= 0) out.device_limit = v.device_limit;
    sawabona_validation_free(&v);
    return out;
}

Usage Client::track_usage(const std::string& event_type, long quantity,
                          const std::optional<std::string>& metadata_json) {
    sawabona_usage u{};
    char* err = nullptr;
    int rc = sawabona_track_usage(static_cast<sawabona_client*>(c_), event_type.c_str(), quantity,
                                  metadata_json ? metadata_json->c_str() : nullptr, &u, &err);
    // SAWABONA_SDK_ERR_USAGE is the documented "recorded offline" success-ish path.
    if (rc != SAWABONA_SDK_OK && rc != SAWABONA_SDK_ERR_USAGE) {
        std::string msg = take(err);
        sawabona_usage_free(&u);
        throw Error(msg.empty() ? "usage tracking failed" : msg);
    }
    take(err);

    Usage out;
    out.status = u.status ? u.status : "";
    out.message = u.message ? u.message : "";
    if (u.current_usage >= 0) out.current_usage = u.current_usage;
    if (u.usage_limit >= 0) out.usage_limit = u.usage_limit;
    sawabona_usage_free(&u);
    return out;
}

bool Client::check_quota(const std::string& event_type, long quantity) {
    return sawabona_check_quota(static_cast<sawabona_client*>(c_), event_type.c_str(), quantity) != 0;
}

bool Client::trusts_kid(const std::string& kid) const {
    return sawabona_client_trusts_kid(static_cast<const sawabona_client*>(c_), kid.c_str()) != 0;
}

bool Client::has_feature(const std::string& feature) {
    return sawabona_has_feature(static_cast<sawabona_client*>(c_), feature.c_str()) != 0;
}

void Client::invalidate_cache() {
    if (sawabona_invalidate_cache(static_cast<sawabona_client*>(c_)) != SAWABONA_SDK_OK)
        throw with_cleanup(Error("the licence was dropped, but its cache files could not be removed"));
}

std::string verify_entitlement(const std::string& envelope_json,
                               const std::map<std::string, std::string>& trusted_keys,
                               long long now_unix) {
    std::vector<const char*> kids, keys;
    kids.reserve(trusted_keys.size());
    keys.reserve(trusted_keys.size());
    for (const auto& kv : trusted_keys) {
        kids.push_back(kv.first.c_str());
        keys.push_back(kv.second.c_str());
    }
    char* claims = nullptr;
    char* err = nullptr;
    int rc = sawabona_verify_entitlement(
        envelope_json.c_str(),
        kids.empty() ? nullptr : kids.data(),
        keys.empty() ? nullptr : keys.data(),
        kids.size(), now_unix, &claims, &err);
    std::string claims_s = take(claims);
    std::string err_s = take(err);
    if (rc != SAWABONA_SDK_OK) {
        throw LicenseInvalid(err_s.empty() ? "entitlement verification failed" : err_s);
    }
    return claims_s;
}

// ---- offline licence token ----------------------------------------------

namespace {

// Reads the licence JSON sawabona_verify_offline_token writes: one object of
// strings, integers, null, an array of strings and an object of strings. It
// decodes escapes itself rather than going through cJSON, which cuts a string
// at an escaped NUL; a field holding one comes back whole.
struct LicenceReader {
    const std::string& t;
    size_t i = 0;

    [[noreturn]] void bad() const { throw Error("the C SDK returned a licence this facade cannot read"); }
    void ws() { while (i < t.size() && (t[i] == ' ' || t[i] == '\n' || t[i] == '\t' || t[i] == '\r')) i++; }
    void expect(char c) { ws(); if (i >= t.size() || t[i] != c) bad(); i++; }
    bool peek(char c) { ws(); return i < t.size() && t[i] == c; }
    bool literal(const char* w) {
        ws();
        size_t n = std::char_traits<char>::length(w);
        if (t.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }

    static void utf8(std::string& o, unsigned cp) {
        if (cp < 0x80) o += static_cast<char>(cp);
        else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            o += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    unsigned hex4() {
        if (i + 4 > t.size()) bad();
        unsigned v = 0;
        for (int k = 0; k < 4; k++) {
            char c = t[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else bad();
        }
        return v;
    }
    std::string str() {
        expect('"');
        std::string o;
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c != '\\') { o += c; continue; }
            if (i >= t.size()) bad();
            c = t[i++];
            switch (c) {
                case '"': o += '"'; break;
                case '\\': o += '\\'; break;
                case '/': o += '/'; break;
                case 'b': o += '\b'; break;
                case 'f': o += '\f'; break;
                case 'n': o += '\n'; break;
                case 'r': o += '\r'; break;
                case 't': o += '\t'; break;
                case 'u': {
                    unsigned cp = hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF && t.compare(i, 2, "\\u") == 0) {
                        i += 2;
                        unsigned lo = hex4();
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(o, cp);
                    break;
                }
                default: bad();
            }
        }
        if (i >= t.size()) bad();
        i++;
        return o;
    }
    long long integer() {
        ws();
        size_t used = 0;
        long long v = 0;
        try { v = std::stoll(t.substr(i), &used); } catch (...) { bad(); }
        i += used;
        return v;
    }
    // Any one value, whatever its type. Reading an unknown key as a string
    // made a C library that added a number-valued key unreadable here.
    void skip() {
        ws();
        if (i >= t.size()) bad();
        char c = t[i];
        if (c == '"') { str(); return; }
        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            i++;
            bool first = true;
            while (!peek(close)) {
                if (!first) expect(',');
                first = false;
                if (close == '}') { str(); expect(':'); }
                skip();
            }
            expect(close);
            return;
        }
        if (literal("true") || literal("false") || literal("null")) return;
        const size_t start = i;
        while (i < t.size() && std::string_view("+-.0123456789eE").find(t[i]) != std::string_view::npos) i++;
        if (i == start) bad();
    }
};

}  // namespace

OfflineLicence verify_offline_token(const std::string& envelope,
                                    const std::map<std::string, std::string>& trusted_keys,
                                    const std::string& product_slug,
                                    long long now_unix) {
    std::vector<const char*> kids, keys;
    kids.reserve(trusted_keys.size());
    keys.reserve(trusted_keys.size());
    for (const auto& kv : trusted_keys) {
        kids.push_back(kv.first.c_str());
        keys.push_back(kv.second.c_str());
    }
    char* licence = nullptr;
    char* reason = nullptr;
    char* err = nullptr;
    int rc = sawabona_verify_offline_token(
        envelope.data(), envelope.size(),
        kids.empty() ? nullptr : kids.data(),
        keys.empty() ? nullptr : keys.data(),
        kids.size(), product_slug.c_str(), now_unix, &licence, &reason, &err);
    std::string licence_s = take(licence);
    std::string reason_s = take(reason);
    std::string err_s = take(err);
    if (rc == SAWABONA_SDK_ERR_INVALID)
        throw OfflineTokenRefused(err_s + " (" + reason_s + ")", reason_s);
    if (rc != SAWABONA_SDK_OK)
        throw Error(err_s.empty() ? "offline token verification failed" : err_s);

    return detail::read_offline_licence(licence_s);
}

OfflineLicence detail::read_offline_licence(const std::string& licence_s) {
    OfflineLicence out;
    LicenceReader r{licence_s};
    r.expect('{');
    bool first = true;
    while (!r.peek('}')) {
        if (!first) r.expect(',');
        first = false;
        std::string key = r.str();
        r.expect(':');
        if (key == "issued_at") out.issued_at = r.integer();
        else if (key == "expires_at") out.expires_at = r.integer();
        else if (key == "quantity") {
            if (!r.literal("null")) out.quantity = static_cast<int32_t>(r.integer());
        } else if (key == "max_activations") {
            if (!r.literal("null")) out.max_activations = static_cast<int32_t>(r.integer());
        } else if (key == "scope") {
            if (r.literal("null")) continue;
            std::vector<std::string> words;
            r.expect('[');
            while (!r.peek(']')) {
                if (!words.empty()) r.expect(',');
                words.push_back(r.str());
            }
            r.expect(']');
            out.scope = std::move(words);
        } else if (key == "metadata") {
            r.expect('{');
            bool f = true;
            while (!r.peek('}')) {
                if (!f) r.expect(',');
                f = false;
                std::string k = r.str();
                r.expect(':');
                out.metadata[k] = r.str();
            }
            r.expect('}');
        } else if (key == "kid") out.kid = r.str();
        else if (key == "license_id") out.license_id = r.str();
        else if (key == "license_key_hash") out.license_key_hash = r.str();
        else if (key == "tenant_id") out.tenant_id = r.str();
        else if (key == "product_slug") out.product_slug = r.str();
        else if (key == "plan_slug") out.plan_slug = r.str();
        else if (key == "tier") out.tier = r.str();
        else r.skip();
    }
    r.expect('}');
    return out;
}

}  // namespace sawabona
