// `plan` and `tier` are two different facts.
//
// Sawabona stores both on the plan row: `slug` identifies the PRODUCT's plan
// ("kk_harmony"), `tier` is the commercial level ("tier2") that every product
// shares at that rank — widget_harmony, litatoli_harmony and pimatika_harmony
// are all tier2. A consumer keyed by slug cannot work from the level alone: it
// sees "tier2" and cannot tell which product's plan the licence holds.
//
// This SDK is a facade over the C SDK, so it does not resolve licences itself:
// the four resolution paths (signed envelope, JWT fallback, plain cache, cached
// signed envelope) live one layer down and are tested there. What must hold
// here is that the facade does not DROP the field on its way across the
// boundary — a wrapper that carries `plan` but silently loses `tier` would make
// the level look absent for every C++ consumer while the C layer had it all
// along.
#include "sawabona.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;

static void ok(bool cond, const char* what) {
    if (cond) { std::printf("  ok: %s\n", what); }
    else      { std::printf("  FAIL: %s\n", what); failures++; }
}

static std::string slurp(const char* path) {
    std::ifstream f(path);
    if (!f) { std::fprintf(stderr, "cannot open %s\n", path); std::exit(2); }
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}

int main() {
    std::printf("sawabona-sdk-cpp plan/tier separation test:\n");

    sawabona::Validation v;
    v.plan = "kk_harmony";
    v.tier = "tier2";
    ok(v.plan != v.tier,
       "plan and tier are independent (collapsing them loses the product)");
    ok(v.plan.value() == "kk_harmony" && v.tier.value() == "tier2",
       "both dimensions survive on the facade type");

    sawabona::Validation u;
    u.plan = "kk_harmony";
    ok(!u.tier.has_value(),
       "an absent tier is nullopt (unknown), never inferred from the slug");

    // The facade must copy the field across the C boundary.
    const std::string src = slurp("src/sawabona.cpp");
    ok(src.find("if (v.tier) out.tier = v.tier;") != std::string::npos,
       "the C->C++ conversion carries the tier (a dropped field would make "
       "the level look absent to every C++ consumer)");

    if (failures) { std::printf("%d FAILED\n", failures); return 1; }
    std::printf("all passed\n");
    return 0;
}
