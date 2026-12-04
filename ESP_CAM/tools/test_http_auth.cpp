#include "http_auth.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>
#include <vector>

namespace {

std::array<std::mutex, 8> mutexes;
size_t mutex_count = 0;
bool fail_mutex = false;
std::atomic<int64_t> now_us{1000000};
bool fail_store = false;
bool fail_commit = false;
bool fail_read = false;
uint32_t random_state = 1;
using Value = std::vector<uint8_t>;
std::map<std::string, Value> committed;
std::map<std::string, Value> working;

esp_err_t copy_string(const std::string &value, char *out, size_t cap)
{
    if (value.empty() || value.size() >= cap) {
        return ESP_FAIL;
    }
    memcpy(out, value.c_str(), value.size() + 1);
    return ESP_OK;
}

void decode(const char *hex, uint8_t *raw, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        unsigned byte = 0;
        assert(sscanf(hex + 2 * i, "%2x", &byte) == 1);
        raw[i] = static_cast<uint8_t>(byte);
    }
}

using Hash = std::array<uint8_t, HttpAuth::kHashLen>;

Hash hash(const uint8_t *salt, const uint8_t *data, size_t n)
{
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, salt, HttpAuth::kSaltLen);
    mbedtls_sha256_update(&ctx, data, n);
    Hash result{};
    mbedtls_sha256_finish(&ctx, result.data());
    return result;
}

std::string hexdigest(const Hash &raw)
{
    char hex[2 * HttpAuth::kHashLen + 1];
    for (size_t i = 0; i < raw.size(); ++i) {
        snprintf(hex + 2 * i, 3, "%02x", static_cast<unsigned>(raw[i]));
    }
    return hex;
}

struct Challenge {
    char salt[2 * HttpAuth::kSaltLen + 1]{};
    char nonce[sizeof(salt)]{};
    char next_salt[sizeof(salt)]{};

    explicit Challenge(HttpAuth &auth)
    {
        assert(auth.challenge(salt, sizeof(salt), nonce, sizeof(nonce), next_salt, sizeof(next_salt)));
    }

    std::string proof(const char *password) const
    {
        uint8_t raw_nonce[HttpAuth::kSaltLen];
        uint8_t raw_salt[HttpAuth::kSaltLen];
        decode(nonce, raw_nonce, sizeof(raw_nonce));
        decode(salt, raw_salt, sizeof(raw_salt));
        const Hash current_hash = hash(raw_salt, reinterpret_cast<const uint8_t *>(password), strlen(password));
        return hexdigest(hash(raw_nonce, current_hash.data(), current_hash.size()));
    }

    std::string passwordHash(const char *password) const
    {
        uint8_t raw_salt[HttpAuth::kSaltLen];
        decode(next_salt, raw_salt, sizeof(raw_salt));
        return hexdigest(hash(raw_salt, reinterpret_cast<const uint8_t *>(password), strlen(password)));
    }
};

httpd_req_t login(HttpAuth &auth, const char *password = "admin")
{
    const Challenge ch(auth);
    char session[HttpAuth::kSessLen + 1]{};
    assert(auth.login("admin", ch.proof(password).c_str(), session, sizeof(session)));
    return {"ui", session, {}};
}

void test_mutex_failure()
{
    fail_mutex = true;
    HttpAuth auth;
    assert(!auth.begin());
    assert(!auth.ready());
    assert(!auth.motionAdmit(nullptr));
    assert(!auth.resetPassword());
    assert(!auth.sessionActive());
    assert(auth.sessionRemainSec() == 0);
    fail_mutex = false;
    puts("PASS auth unavailable without mutex");
}

void test_session_replacement()
{
    HttpAuth auth;
    assert(auth.begin());
    auto first = login(auth);
    char snapshot[HttpAuth::kSessLen + 1]{};
    assert(auth.snapshotSession(&first, snapshot, sizeof(snapshot)));
    assert(auth.sessionMatchesSnapshot(snapshot));
    now_us += 301000000LL;
    assert(!auth.sessionActive());

    auto second = login(auth);
    assert(auth.sessionEndPending());
    assert(!auth.motionAdmit(&second));
    assert(auth.takeSessionEnd());
    assert(!auth.takeSessionEnd());
    assert(auth.motionAdmit(&second));
    char token[HttpAuth::kTokenLen + 1]{};
    assert(auth.operatorToken(&second, token, sizeof(token)) == AuthWrite::Applied);
    httpd_req_t service{second.client, second.session, std::string("Bearer ") + token};
    assert(auth.motionAdmit(&service));
    char token_snapshot[HttpAuth::kTokenLen + 1]{};
    assert(auth.snapshotApiToken(&service, token_snapshot, sizeof(token_snapshot)));
    assert(auth.reissueToken(&second, token, sizeof(token)) == AuthWrite::Applied);
    assert(!auth.apiTokenMatchesSnapshot(token_snapshot));
    assert(!auth.motionAdmit(&service));
    assert(auth.motionAdmit(&second));
    assert(!auth.sessionMatchesSnapshot(snapshot));
    assert(!auth.snapshotSession(&first, snapshot, sizeof(snapshot)));
    assert(!auth.logout(&first));
    assert(auth.logout(&second));
    assert(auth.takeSessionEnd());
    puts("PASS expired session replacement and coherent caller snapshots");
}

void test_nvs_failures()
{
    HttpAuth auth;
    assert(auth.begin());
    auto req = login(auth);
    const auto old_store = committed;
    const Challenge challenge(auth);
    const uint32_t old_ttl = auth.sessionTtlSec();
    char token[HttpAuth::kTokenLen + 1]{};
    assert(auth.operatorToken(&req, token, sizeof(token)) == AuthWrite::Applied);
    const std::string old_token = token;

    fail_store = true;
    assert(!auth.resetPassword());
    assert(auth.operatorSession(&req, false));
    assert(auth.setSessionTtlSec(&req, 30) == AuthWrite::StoreFailed);
    assert(auth.reissueToken(&req, token, sizeof(token)) == AuthWrite::StoreFailed);
    fail_store = false;

    fail_commit = true;
    assert(!auth.resetPassword());
    assert(auth.operatorSession(&req, false));
    assert(auth.setSessionTtlSec(&req, 30) == AuthWrite::StoreFailed);
    assert(auth.reissueToken(&req, token, sizeof(token)) == AuthWrite::StoreFailed);
    fail_commit = false;

    assert(auth.operatorToken(&req, token, sizeof(token)) == AuthWrite::Applied);
    assert(token == old_token);
    assert(auth.sessionTtlSec() == old_ttl);
    assert(committed == old_store);
    char replacement[HttpAuth::kSessLen + 1]{};
    assert(auth.login("admin", challenge.proof("admin").c_str(), replacement, sizeof(replacement)));
    assert(!auth.login("admin", challenge.proof("admin").c_str(), replacement, sizeof(replacement)));
    puts("PASS rejected NVS writes keep existing credentials, session, token, and TTL");
}

void test_concurrent_reset()
{
    HttpAuth auth;
    assert(auth.begin());
    auto req = login(auth);
    assert(auth.setSessionTtlSec(&req, 30) == AuthWrite::Applied);
    assert(auth.sessionTtlSec() == 30);
    assert(auth.sessionRemainSec() == 30);
    const Challenge challenge(auth);

    std::thread reset([&] { assert(auth.resetPassword()); });
    std::thread observe([&] {
        for (size_t i = 0; i < 100; ++i) {
            (void)auth.sessionActive();
            (void)auth.sessionRemainSec();
            char session[HttpAuth::kSessLen + 1];
            (void)auth.snapshotSession(&req, session, sizeof(session));
            auth.expireIdle();
        }
    });
    reset.join();
    observe.join();
    assert(!auth.authorized(&req, false));
    assert(auth.takeSessionEnd());
    assert(auth.setPassword(&req, challenge.proof("admin").c_str(),
                            challenge.passwordHash("new").c_str()) == AuthWrite::Rejected);
    auto next = login(auth);
    const Challenge next_challenge(auth);
    assert(auth.setPassword(&next, next_challenge.proof("admin").c_str(),
                            next_challenge.passwordHash("new").c_str()) == AuthWrite::Applied);
    next = login(auth, "new");
    assert(auth.authorized(&next, false));
    puts("PASS concurrent session observation, reset, and password change");
}

void test_unreadable_nvs()
{
    fail_read = true;
    HttpAuth auth;
    const auto old_store = committed;
    assert(auth.begin());
    char salt[40]{}, nonce[40]{}, next_salt[40]{};
    assert(!auth.challenge(salt, sizeof(salt), nonce, sizeof(nonce), next_salt, sizeof(next_salt)));
    assert(committed == old_store);
    fail_read = false;
    puts("PASS unreadable NVS does not provision factory credentials");
}

} // namespace

esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *name, char *out, size_t cap)
{
    return copy_string(strcmp(name, "X-Esp-Client") == 0 ? req->client : req->authorization, out, cap);
}

esp_err_t httpd_req_get_cookie_val(httpd_req_t *req, const char *, char *out, size_t *cap)
{
    return copy_string(req->session, out, *cap);
}

SemaphoreHandle_t xSemaphoreCreateMutex()
{
    assert(mutex_count < mutexes.size());
    return fail_mutex ? nullptr : &mutexes[mutex_count++];
}

int xSemaphoreTake(SemaphoreHandle_t mu, uint32_t)
{
    mu->lock();
    return pdTRUE;
}

void xSemaphoreGive(SemaphoreHandle_t mu) { mu->unlock(); }

int64_t esp_timer_get_time() { return now_us.load(); }

void esp_fill_random(void *out, size_t n)
{
    auto *bytes = static_cast<uint8_t *>(out);
    for (size_t i = 0; i < n; ++i) {
        random_state = random_state * 1664525u + 1013904223u;
        bytes[i] = static_cast<uint8_t>(random_state >> 24);
    }
}

esp_err_t nvs_open(const char *, nvs_open_mode_t mode, nvs_handle_t *out)
{
    if (mode == NVS_READONLY && fail_read) {
        return ESP_FAIL;
    }
    if (mode == NVS_READONLY && committed.empty()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    working = committed;
    *out = 1;
    return ESP_OK;
}

void nvs_close(nvs_handle_t) { working.clear(); }

esp_err_t nvs_get_blob(nvs_handle_t, const char *key, void *out, size_t *size)
{
    const auto it = working.find(key);
    if (it == working.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (it->second.size() > *size) {
        return ESP_FAIL;
    }
    *size = it->second.size();
    memcpy(out, it->second.data(), *size);
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *size)
{
    return nvs_get_blob(h, key, out, size);
}

esp_err_t nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *out)
{
    size_t size = sizeof(*out);
    return nvs_get_blob(h, key, out, &size);
}

esp_err_t nvs_set_blob(nvs_handle_t, const char *key, const void *value, size_t size)
{
    if (fail_store) {
        return ESP_FAIL;
    }
    const auto *start = static_cast<const uint8_t *>(value);
    working[key] = Value(start, start + size);
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    return nvs_set_blob(h, key, value, strlen(value) + 1);
}

esp_err_t nvs_set_u32(nvs_handle_t h, const char *key, uint32_t value)
{
    return nvs_set_blob(h, key, &value, sizeof(value));
}

esp_err_t nvs_erase_key(nvs_handle_t, const char *key)
{
    return working.erase(key) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_commit(nvs_handle_t)
{
    if (fail_commit) {
        return ESP_FAIL;
    }
    committed = working;
    return ESP_OK;
}

void mbedtls_sha256_init(mbedtls_sha256_context *) {}
int mbedtls_sha256_starts(mbedtls_sha256_context *ctx, int)
{
    ctx->state = 2166136261u;
    return 0;
}

int mbedtls_sha256_update(mbedtls_sha256_context *ctx, const unsigned char *data, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        ctx->state = (ctx->state ^ data[i]) * 16777619u;
    }
    return 0;
}

int mbedtls_sha256_finish(mbedtls_sha256_context *ctx, unsigned char *out)
{
    for (size_t i = 0; i < HttpAuth::kHashLen; ++i) {
        ctx->state = ctx->state * 1664525u + 1013904223u;
        out[i] = static_cast<uint8_t>(ctx->state >> 24);
    }
    return 0;
}

void mbedtls_sha256_free(mbedtls_sha256_context *) {}

int main()
{
    test_mutex_failure();
    test_session_replacement();
    test_nvs_failures();
    test_concurrent_reset();
    test_unreadable_nvs();
}
