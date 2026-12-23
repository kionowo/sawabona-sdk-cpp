// Offline usage take-and-clear + replay + rebuffer — INHERITANCE lock.
//
// The offline-usage replay protocol (buffer deltas while offline, then on the
// next successful contact atomically take-and-clear the buffer and replay each
// delta to POST /api/v1/licenses/usage before the live event, re-buffering on
// failure) lives ENTIRELY in the C SDK (sawabona-sdk-c: cache_take_deltas /
// replay_offline_usage inside sawabona_track_usage). The C++ SDK is a thin RAII
// facade over that C client (sawabona::Client::track_usage → sawabona_track_usage,
// with NO C++-side usage buffer), so it inherits the protocol by construction.
//
// This test does NOT re-implement the protocol. It drives the C++ PUBLIC
// interface (sawabona::Client::track_usage / ::validate) against a real
// in-process mock HTTP server and asserts the inherited behaviour end-to-end:
//
//  1. reconnect replay — units buffered by the C++ handle while offline are
//     replayed exactly once on the next successful C++ call, and the buffer
//     empties (a second call does NOT re-send the already-replayed units);
//  2. token-refresh preservation — a C++ validate() that rewrites the cache
//     entry with a fresh token MERGES prior buffered deltas rather than dropping
//     them, and they replay exactly once afterwards;
//  3. concurrent_replay (ported from sawabona-sdk-ts) — the C suite's
//     interleave_mock plays a lost replay of key A interleaved with new usage
//     under key B, and this suite drives it through the C++ track_usage: the
//     two keys never share a bucket and each is charged once.
//
// The mock server counts total `units` received across all usage POSTs through a
// shared (mmap) counter, so "exactly once" is checked against ground truth. The
// cache-seal helpers and mock server are observation-only test infrastructure.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* strcasestr */
#endif
#include "sawabona.hpp"

extern "C" {
#include "sawabona_proof.h"
}
#include "interleave_mock.h"

#include <cjson/cJSON.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <string>

#include <unistd.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static const char *CACHE_DIR   = "/tmp/sawabona-cpp-replay-test-cache";
static const char *LICENSE_KEY = "TEST-REPLAY-LICENSE-KEY-CPP";
static const char *PRODUCT     = "demo";
static const char *UNREACHABLE = "http://127.0.0.1:9"; /* refused → offline */
static const char *EVENT       = "api_call";

#define N_OFFLINE 5   /* units buffered while offline before the reconnect */

/* ---- cache-seal helpers (reconstruct the SDK's sealed on-disk format) ----- */

static char *sha256hex(const char *s) {
    char *hex = nullptr, *e = nullptr;
    if (sawabona_sha256_hex((const unsigned char *)s, strlen(s), &hex, &e) != SAWABONA_OK) {
        sawabona_string_free(e); return nullptr;
    }
    char *owned = strdup(hex); sawabona_string_free(hex); return owned;
}
static char *hmac_hex(const char *key, const char *data) {
    char *mac = nullptr, *e = nullptr;
    if (sawabona_hmac_sha256((const unsigned char *)key, strlen(key),
                             (const unsigned char *)data, strlen(data), &mac, &e) != SAWABONA_OK) {
        sawabona_string_free(e); return nullptr;
    }
    char *owned = strdup(mac); sawabona_string_free(mac); return owned;
}
static char *device_hash(void) {
    char host[256] = {0};
    if (gethostname(host, sizeof host - 1) != 0) strcpy(host, "unknown");
    char in[512]; snprintf(in, sizeof in, "%s:%s", PRODUCT, host);
    return sha256hex(in);
}
static char *cache_file_path(void) {
    char *kh = sha256hex(LICENSE_KEY);
    if (!kh) return nullptr;
    kh[16] = '\0';
    char *p = (char *)malloc(strlen(CACHE_DIR) + 64);
    if (p) sprintf(p, "%s/license_%s.json", CACHE_DIR, kh);
    free(kh); return p;
}
static char *seal_mac(const char *serialized) {
    char *dh = device_hash(); if (!dh) return nullptr;
    char keyin[600]; snprintf(keyin, sizeof keyin, "cache:%s", dh); free(dh);
    char *seal = sha256hex(keyin); if (!seal) return nullptr;
    char *mac = hmac_hex(seal, serialized); free(seal); return mac;
}

/* Write a valid sealed entry with a token, big quota and empty deltas. */
static int seed_cache(void) {
    cJSON *inner = cJSON_CreateObject();
    cJSON_AddStringToObject(inner, "token", "seed-token");
    cJSON_AddArrayToObject(inner, "features");
    cJSON_AddStringToObject(inner, "expires_at", "");
    cJSON_AddNumberToObject(inner, "quota", 1e9);
    cJSON_AddObjectToObject(inner, "usage_deltas");
    cJSON_AddNumberToObject(inner, "cached_at", (double)time(NULL));
    char *data = cJSON_PrintUnformatted(inner); cJSON_Delete(inner);
    if (!data) return -1;
    char *mac = seal_mac(data); if (!mac) { free(data); return -1; }
    cJSON *outer = cJSON_CreateObject();
    cJSON_AddStringToObject(outer, "data", data);
    cJSON_AddStringToObject(outer, "mac", mac);
    char *txt = cJSON_PrintUnformatted(outer);
    cJSON_Delete(outer); free(data); free(mac);
    if (!txt) return -1;
    char *path = cache_file_path(); int rc = -1;
    if (path) { FILE *f = fopen(path, "wb"); if (f) { fwrite(txt, 1, strlen(txt), f); fclose(f); rc = 0; } free(path); }
    free(txt); return rc;
}

/* Read the on-disk buffered delta for EVENT (verifying the seal). -1 if the
 * entry is missing / unsealed; 0 when the key is absent (empty buffer). */
/* Buffered usage moved OUT of the token entry and into its own sealed file: a
 * usage event is recorded before anything has validated, so its home cannot be
 * the validation's home. The shape inside is unchanged. */
static char *spool_file_path(void) {
    char *kh = sha256hex(LICENSE_KEY);
    if (!kh) return nullptr;
    kh[16] = '\0';
    char *p = (char *)malloc(strlen(CACHE_DIR) + 64);
    if (p) sprintf(p, "%s/license_%s.usage.json", CACHE_DIR, kh);
    free(kh);
    return p;
}

static long read_delta_at(char *path);

/* What is buffered is the spool AND anything an older version left inside the
 * entry — which is exactly what a take drains. */
static long read_delta(void) {
    long spool = read_delta_at(spool_file_path());
    long entry = read_delta_at(cache_file_path());
    if (spool < 0 && entry < 0) return -1;
    return (spool < 0 ? 0 : spool) + (entry < 0 ? 0 : entry);
}

static long read_delta_at(char *path) {
    if (!path) return -1;
    FILE *f = fopen(path, "rb"); free(path);
    if (!f) return -1;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return -1; }
    char *txt = (char *)malloc((size_t)sz + 1);
    if (!txt) { fclose(f); return -1; }
    size_t rd = fread(txt, 1, (size_t)sz, f); fclose(f); txt[rd] = '\0';
    cJSON *outer = cJSON_Parse(txt); free(txt);
    if (!outer) return -1;
    cJSON *jd = cJSON_GetObjectItemCaseSensitive(outer, "data");
    cJSON *jm = cJSON_GetObjectItemCaseSensitive(outer, "mac");
    long delta = -1;
    if (cJSON_IsString(jd) && cJSON_IsString(jm)) {
        char *want = seal_mac(jd->valuestring);
        if (want && strcmp(want, jm->valuestring) == 0) {
            cJSON *inner = cJSON_Parse(jd->valuestring);
            if (inner) {
                /* Each event holds a list of buckets, one per idempotency key. */
                cJSON *deltas = cJSON_GetObjectItemCaseSensitive(inner, "usage_deltas");
                cJSON *list = deltas ? cJSON_GetObjectItemCaseSensitive(deltas, EVENT) : nullptr;
                delta = 0; /* 0 = empty buffer */
                cJSON *b = nullptr;
                if (cJSON_IsArray(list)) {
                    cJSON_ArrayForEach(b, list) {
                        cJSON *ju = cJSON_GetObjectItemCaseSensitive(b, "units");
                        if (cJSON_IsNumber(ju)) delta += (long)ju->valuedouble;
                    }
                }
                cJSON_Delete(inner);
            }
        }
        free(want);
    }
    cJSON_Delete(outer);
    return delta;
}

/* ---- mock HTTP server (challenge / validate / usage) --------------------- */

static long parse_units(const char *body) {
    const char *k = strstr(body, "\"units\"");
    if (!k) return 0;
    k += 7;
    while (*k && (*k == ':' || *k == ' ')) k++;
    return strtol(k, NULL, 10);
}

static void send_json(int fd, const char *body) {
    char hdr[256];
    int bl = (int)strlen(body);
    int hl = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
        "Content-Length: %d\r\nConnection: close\r\n\r\n", bl);
    if (write(fd, hdr, (size_t)hl) < 0) return;
    if (write(fd, body, (size_t)bl) < 0) return;
}

/* shared[0] = total units received on /licenses/usage; shared[1] = #usage reqs. */
static void handle_conn(int fd, long *shared) {
    char req[16384]; size_t len = 0; ssize_t n;
    size_t body_start = 0; long clen = -1;
    while (len < sizeof(req) - 1) {
        n = read(fd, req + len, sizeof(req) - 1 - len);
        if (n <= 0) break;
        len += (size_t)n; req[len] = '\0';
        if (!body_start) {
            char *he = strstr(req, "\r\n\r\n");
            if (he) {
                body_start = (size_t)(he - req) + 4;
                char *cl = strcasestr(req, "Content-Length:");
                if (cl) clen = strtol(cl + 15, NULL, 10);
            }
        }
        if (body_start && (clen < 0 || (long)(len - body_start) >= clen)) break;
    }
    const char *body = req + body_start;
    if (strstr(req, "/geometric-proof/challenge")) {
        send_json(fd, "{\"challenge_id\":\"chal_kat0000000001\",\"seed\":7654321,"
                      "\"ops\":[{\"op_type\":\"rotate\",\"params\":{\"angle\":180}}],"
                      "\"require_gpv\":false}");
    } else if (strstr(req, "/licenses/validate")) {
        /* token middle segment = base64url({"features":[]}) so jwt decode is clean */
        send_json(fd, "{\"token\":\"a.eyJmZWF0dXJlcyI6W119.c\",\"expires_at\":\"\",\"quota\":1000000000}");
    } else if (strstr(req, "/licenses/usage")) {
        shared[0] += parse_units(body);
        shared[1] += 1;
        send_json(fd, "{\"status\":\"ok\",\"current_usage\":0,\"usage_limit\":1000000000}");
    } else {
        send_json(fd, "{}");
    }
}

static void run_mock_server(int lfd, long *shared) {
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) { if (errno == EINTR) continue; break; }
        handle_conn(cfd, shared);
        close(cfd);
    }
    _exit(0);
}

/* Bind an ephemeral loopback port; returns the listening fd and sets *port. */
static int start_listener(int *port) {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) return -1;
    int one = 1; setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = 0;
    if (bind(lfd, (struct sockaddr *)&a, sizeof a) != 0) { close(lfd); return -1; }
    if (listen(lfd, 16) != 0) { close(lfd); return -1; }
    socklen_t al = sizeof a;
    if (getsockname(lfd, (struct sockaddr *)&a, &al) != 0) { close(lfd); return -1; }
    *port = ntohs(a.sin_port);
    return lfd;
}

/* ---- C++ client factory (drives the PUBLIC facade) ----------------------- */

static sawabona::Config config_for(const char *url) {
    sawabona::Config cfg;
    cfg.server_url = url;
    cfg.allow_insecure_http = true;  // a loopback test engine
    cfg.license_key = LICENSE_KEY;
    cfg.product_slug = PRODUCT;
    cfg.cache_dir = std::string(CACHE_DIR);
    cfg.timeout_seconds = 3;
    cfg.retry_attempts = 1;              /* offline path: fail fast to buffering */
    cfg.allow_unsigned_fallback = true;  /* no pinned key in this test */
    return cfg;
}

static void reset_cache_dir(void) {
    char cmd[256]; snprintf(cmd, sizeof cmd, "rm -rf %s", CACHE_DIR); int r = system(cmd); (void)r;
    mkdir(CACHE_DIR, 0700);
}

/* ---- tests --------------------------------------------------------------- */

static int test_reconnect_replay(const char *mock_url, long *shared) {
    int fails = 0;
    reset_cache_dir();
    if (seed_cache() != 0) { fprintf(stderr, "  FAIL: seed_cache\n"); return 1; }
    shared[0] = 0; shared[1] = 0;

    /* Phase A — buffer N units through the C++ handle while the server is
     * unreachable. Scope the client so its RAII destructor flushes before read. */
    {
        sawabona::Client off(config_for(UNREACHABLE));
        for (int i = 0; i < N_OFFLINE; i++) {
            sawabona::Usage u = off.track_usage(EVENT, 1);
            if (!u.offline()) {
                fprintf(stderr, "  FAIL: expected offline status from C++ track_usage, got '%s'\n",
                        u.status.c_str());
                fails++;
            }
        }
    }

    long buffered = read_delta();
    if (buffered != N_OFFLINE) {
        fprintf(stderr, "  FAIL: expected %d units buffered offline, got %ld\n", N_OFFLINE, buffered);
        return 1;
    }
    printf("  ok: %d units buffered offline via C++ track_usage (status==offline)\n", N_OFFLINE);

    /* Phase B — reconnect: a successful live C++ call replays the whole buffer. */
    {
        sawabona::Client on(config_for(mock_url));
        sawabona::Usage u = on.track_usage(EVENT, 1);  /* replay buffered N, then post live 1 */
        if (u.offline()) { fprintf(stderr, "  FAIL: live C++ call still reports offline\n"); fails++; }

        long after1 = read_delta();
        if (after1 != 0) { fprintf(stderr, "  FAIL: buffer not emptied after replay (delta=%ld)\n", after1); fails++; }
        if (shared[0] != N_OFFLINE + 1) {
            fprintf(stderr, "  FAIL: server saw %ld units after reconnect, expected %d\n", shared[0], N_OFFLINE + 1);
            fails++;
        }

        /* Phase C — a second live call must NOT re-send the already-replayed units. */
        on.track_usage(EVENT, 1);
    }
    if (shared[0] != N_OFFLINE + 2) {
        fprintf(stderr, "  FAIL: buffered units re-sent on the 2nd call (server total=%ld, expected %d)\n",
                shared[0], N_OFFLINE + 2);
        fails++;
    }
    if (!fails)
        printf("  ok: C++ inherits replay — buffered units replayed EXACTLY once (server total=%ld) and buffer empties\n",
               shared[0]);
    return fails;
}

static int test_token_refresh_preserves(const char *mock_url, long *shared) {
    int fails = 0;
    reset_cache_dir();
    shared[0] = 0; shared[1] = 0;

    sawabona::Client a(config_for(mock_url));

    /* 1. Online validate creates a fresh cache entry with a token. */
    try {
        sawabona::Validation v = a.validate();
        (void)v;
    } catch (const sawabona::Error &e) {
        fprintf(stderr, "  FAIL: initial validate threw: %s\n", e.what());
        return 1;
    }

    /* 2. Buffer N units offline onto that entry (separate offline handle). */
    {
        sawabona::Client off(config_for(UNREACHABLE));
        for (int i = 0; i < N_OFFLINE; i++) off.track_usage(EVENT, 1);
    }
    if (read_delta() != N_OFFLINE) {
        fprintf(stderr, "  FAIL: expected %d buffered before refresh, got %ld\n", N_OFFLINE, read_delta());
        return 1;
    }

    /* 3. Re-validate (token refresh): the fresh token must NOT drop the buffer. */
    try {
        sawabona::Validation v2 = a.validate();
        (void)v2;
    } catch (const sawabona::Error &e) {
        fprintf(stderr, "  FAIL: refresh validate threw: %s\n", e.what());
        return 1;
    }

    long after_refresh = read_delta();
    if (after_refresh != N_OFFLINE) {
        fprintf(stderr, "  FAIL: token refresh DROPPED buffered deltas (got %ld, expected %d)\n",
                after_refresh, N_OFFLINE);
        fails++;
    } else {
        printf("  ok: token refresh preserved %d buffered units\n", N_OFFLINE);
    }

    /* 4. A live call now replays the preserved buffer exactly once. */
    shared[0] = 0;
    a.track_usage(EVENT, 1);
    if (shared[0] != N_OFFLINE + 1) {
        fprintf(stderr, "  FAIL: preserved buffer not replayed exactly once (server=%ld, expected %d)\n",
                shared[0], N_OFFLINE + 1);
        fails++;
    } else {
        printf("  ok: preserved buffer replayed exactly once after refresh (server total=%ld)\n", shared[0]);
    }
    return fails;
}

/* concurrent_replay through the C++ facade: the scenario and its checks are the
 * C suite's interleave_mock.c, driven here by sawabona::Client::track_usage. */
static int test_interleave(int mode, const char *title, int calls) {
    printf("  concurrent_replay — %s:\n", title);
    fflush(stdout);
    const char *dir = "/tmp/sawabona-cpp-interleave-cache";
    int port = sawabona_interleave_start(mode, dir, LICENSE_KEY, PRODUCT);
    if (port < 0) { fprintf(stderr, "  FAIL: interleave mock did not start\n"); return 1; }
    {
        sawabona::Config cfg = config_for(("http://127.0.0.1:" + std::to_string(port)).c_str());
        cfg.cache_dir = std::string(dir);
        try {
            sawabona::Client c(cfg);
            for (int i = 0; i < calls; i++) c.track_usage("live", 1);
        } catch (const sawabona::Error &e) {
            fprintf(stderr, "  FAIL: C++ client threw: %s\n", e.what());
            sawabona_interleave_finish();
            return 1;
        }
    }
    return sawabona_interleave_finish();
}

int main(void) {
    printf("sawabona-sdk-cpp offline usage replay INHERITANCE test:\n");

    long *shared = (long *)mmap(NULL, 2 * sizeof(long), PROT_READ | PROT_WRITE,
                                MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) { perror("mmap"); return 1; }
    shared[0] = 0; shared[1] = 0;

    int port = 0;
    int lfd = start_listener(&port);
    if (lfd < 0) { fprintf(stderr, "could not start listener\n"); return 1; }

    pid_t srv = fork();
    if (srv < 0) { perror("fork"); return 1; }
    if (srv == 0) { run_mock_server(lfd, shared); /* never returns */ }
    close(lfd);  /* parent does not accept */

    char mock_url[64];
    snprintf(mock_url, sizeof mock_url, "http://127.0.0.1:%d", port);

    int fails = 0;
    fails += test_reconnect_replay(mock_url, shared);
    fails += test_token_refresh_preserves(mock_url, shared);
    fails += test_interleave(SAWABONA_INTERLEAVE_REFUSED,
                             "cache level: a re-buffer after take never merges into another key's bucket", 1);
    fails += test_interleave(SAWABONA_INTERLEAVE_LOST_ANSWER,
                             "end to end: a lost replay interleaved with new usage charges each key once", 2);

    kill(srv, SIGTERM);
    waitpid(srv, NULL, 0);

    if (fails) { printf("FAILED (%d)\n", fails); return 1; }
    printf("all passed\n");
    return 0;
}
