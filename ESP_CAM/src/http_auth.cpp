#include "http_auth.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include "nvs.h"

static const char *TAG = "auth";
static const char *kNs = "auth";
static const char *kUser = "user";
static const char *kPass = "pass"; /* старый открытый пароль, после миграции стирается */
static const char *kSalt = "salt"; /* прежняя пара, читается только пока нет pw */
static const char *kHash = "ph";
static const char *kPw = "pw"; /* salt || hash, ровно 48 байт */
static const char *kTok = "token";
static const char *kTtl = "ttl";

struct PasswordRecord {
    uint8_t salt[HttpAuth::kSaltLen];
    uint8_t hash[HttpAuth::kHashLen];
};
static_assert(sizeof(PasswordRecord) == 48, "password record is salt and hash without padding");
static_assert(sizeof(PasswordRecord) == HttpAuth::kSaltLen + HttpAuth::kHashLen,
              "password record is only salt and hash");
static constexpr int64_t kNonceTtlUs = 60LL * 1000000LL;

namespace {

class AuthLock {
public:
    explicit AuthLock(SemaphoreHandle_t mu)
        : mu_(mu && xSemaphoreTake(mu, portMAX_DELAY) == pdTRUE ? mu : nullptr) {}
    ~AuthLock() { if (mu_) { xSemaphoreGive(mu_); } }
    explicit operator bool() const { return mu_ != nullptr; }
    AuthLock(const AuthLock &) = delete;
    AuthLock &operator=(const AuthLock &) = delete;

private:
    SemaphoreHandle_t mu_;
};

void fillAlnum(char *out, size_t len)
{
    static const char kAbc[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    uint8_t rnd[64];
    if (len > sizeof(rnd)) {
        len = sizeof(rnd);
    }
    esp_fill_random(rnd, len);
    for (size_t i = 0; i < len; ++i) {
        out[i] = kAbc[rnd[i] % (sizeof(kAbc) - 1)];
    }
    out[len] = '\0';
}

bool constEq(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    const size_t na = strlen(a);
    const size_t nb = strlen(b);
    if (na != nb) {
        return false;
    }
    unsigned diff = 0;
    for (size_t i = 0; i < na; ++i) {
        diff |= static_cast<unsigned>(static_cast<unsigned char>(a[i]) ^
                                      static_cast<unsigned char>(b[i]));
    }
    return diff == 0;
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool hexToRaw(const char *hex, uint8_t *out, size_t out_len)
{
    if (!hex || !out || strlen(hex) != out_len * 2) {
        return false;
    }
    for (size_t i = 0; i < out_len; ++i) {
        const int hi = hexVal(hex[i * 2]);
        const int lo = hexVal(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void rawToHex(const uint8_t *in, size_t n, char *out, size_t cap)
{
    static const char kHex[] = "0123456789abcdef";
    if (!out || cap < n * 2 + 1) {
        if (out && cap > 0) {
            out[0] = '\0';
        }
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        out[i * 2] = kHex[in[i] >> 4];
        out[i * 2 + 1] = kHex[in[i] & 0x0F];
    }
    out[n * 2] = '\0';
}

bool sha256Cat(const uint8_t *a, size_t na, const uint8_t *b, size_t nb, uint8_t out[32])
{
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int rc = mbedtls_sha256_starts(&ctx, 0);
    if (rc == 0 && na > 0) {
        rc = mbedtls_sha256_update(&ctx, a, na);
    }
    if (rc == 0 && nb > 0) {
        rc = mbedtls_sha256_update(&ctx, b, nb);
    }
    if (rc == 0) {
        rc = mbedtls_sha256_finish(&ctx, out);
    }
    mbedtls_sha256_free(&ctx);
    return rc == 0;
}

bool rawEq(const uint8_t *a, const uint8_t *b, size_t n)
{
    unsigned diff = 0;
    for (size_t i = 0; i < n; ++i) {
        diff |= static_cast<unsigned>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace

void HttpAuth::mintSession()
{
    if (sess_[0] != '\0') {
        end_.note();
    }
    fillAlnum(sess_, kSessLen);
    touchSession();
}

void HttpAuth::touchSession()
{
    sess_touch_us_ = esp_timer_get_time();
}

void HttpAuth::clearSession()
{
    sess_[0] = '\0';
    sess_touch_us_ = 0;
}

bool HttpAuth::sessionValid() const
{
    if (sess_[0] == '\0') {
        return false;
    }
    const int64_t touch = sess_touch_us_;
    if (touch <= 0) {
        return false;
    }
    const int64_t age_us = esp_timer_get_time() - touch;
    const int64_t ttl_us =
        static_cast<int64_t>(sess_ttl_sec_.load(std::memory_order_relaxed)) * 1000000LL;
    /* Отрицательный age — скачок таймера, сессию не рвём. */
    if (age_us < 0) {
        return true;
    }
    return age_us <= ttl_us;
}

bool HttpAuth::sessionActive() const
{
    const AuthLock lock(mu_);
    return lock && sessionValid();
}

uint32_t HttpAuth::sessionRemainSec() const
{
    const AuthLock lock(mu_);
    if (!lock || !sessionValid()) {
        return 0;
    }
    const uint32_t ttl = sess_ttl_sec_.load(std::memory_order_relaxed);
    const int64_t touch = sess_touch_us_;
    const int64_t age_us = esp_timer_get_time() - touch;
    const int64_t ttl_us = static_cast<int64_t>(ttl) * 1000000LL;
    if (age_us < 0) {
        return ttl;
    }
    const int64_t left = ttl_us - age_us;
    if (left <= 0) {
        return 0;
    }
    return static_cast<uint32_t>((left + 999999) / 1000000);
}

void HttpAuth::clearNonce()
{
    nonce_arm_ = false;
    nonce_us_ = 0;
    memset(nonce_, 0, sizeof(nonce_));
    memset(newsalt_, 0, sizeof(newsalt_));
}

bool HttpAuth::nonceFresh() const
{
    if (!nonce_arm_) {
        return false;
    }
    const int64_t age = esp_timer_get_time() - nonce_us_;
    if (age < 0) {
        return true;
    }
    return age <= kNonceTtlUs;
}

void HttpAuth::sealPlain(const char *pass)
{
    if (!pass || pass[0] == '\0' || strlen(pass) >= kPassMax) {
        return;
    }
    PasswordRecord next{};
    esp_fill_random(next.salt, sizeof(next.salt));
    if (sha256Cat(next.salt, sizeof(next.salt), reinterpret_cast<const uint8_t *>(pass),
                  strlen(pass), next.hash) && applyPassword(next.salt, next.hash)) {
        eraseLegacyPassword();
        ESP_LOGI(TAG, "password sealed");
    } else {
        ESP_LOGW(TAG, "password hash not stored");
    }
}

bool HttpAuth::consumeProof(const char *proof_hex)
{
    uint8_t got[kHashLen] = {};
    uint8_t expect[kHashLen] = {};
    const bool fresh = hash_ok_ && nonceFresh();
    const bool dec = fresh && hexToRaw(proof_hex, got, sizeof(got));
    const bool hashed = dec && sha256Cat(nonce_, sizeof(nonce_), hash_, sizeof(hash_), expect);
    clearNonce();
    if (!hashed) {
        return false;
    }
    return rawEq(got, expect, sizeof(got));
}

namespace {

enum class PwRead { Absent, Ready, Corrupt };

PwRead read_password(nvs_handle_t h, PasswordRecord *out)
{
    size_t n = sizeof(PasswordRecord);
    const esp_err_t rc = nvs_get_blob(h, kPw, out, &n);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return PwRead::Absent;
    }
    if (rc == ESP_OK && n == sizeof(PasswordRecord)) {
        return PwRead::Ready;
    }
    return PwRead::Corrupt;
}

PwRead read_legacy_password(nvs_handle_t h, PasswordRecord *out)
{
    size_t ns = HttpAuth::kSaltLen;
    size_t nh = HttpAuth::kHashLen;
    const esp_err_t salt = nvs_get_blob(h, kSalt, out->salt, &ns);
    const esp_err_t hash = nvs_get_blob(h, kHash, out->hash, &nh);
    if (salt == ESP_ERR_NVS_NOT_FOUND && hash == ESP_ERR_NVS_NOT_FOUND) {
        return PwRead::Absent;
    }
    return salt == ESP_OK && hash == ESP_OK && ns == HttpAuth::kSaltLen && nh == HttpAuth::kHashLen
        ? PwRead::Ready : PwRead::Corrupt;
}

} // namespace

bool HttpAuth::load()
{
    snprintf(user_, sizeof(user_), "admin");
    api_token_[0] = '\0';
    sess_ttl_sec_.store(kSessTtlDefSec, std::memory_order_relaxed);
    hash_ok_ = false;
    password_corrupt_ = false;
    memset(salt_, 0, sizeof(salt_));
    memset(hash_, 0, sizeof(hash_));

    nvs_handle_t h{};
    const esp_err_t opened = nvs_open(kNs, NVS_READONLY, &h);
    if (opened == ESP_ERR_NVS_NOT_FOUND) {
        return true;
    }
    if (opened != ESP_OK) {
        password_corrupt_ = true;
        ESP_LOGE(TAG, "auth NVS read failed: %s", esp_err_to_name(opened));
        return false;
    }
    size_t n = sizeof(user_);
    if (nvs_get_str(h, kUser, user_, &n) != ESP_OK || user_[0] == '\0') {
        snprintf(user_, sizeof(user_), "admin");
    }
    n = sizeof(api_token_);
    const esp_err_t token_rc = nvs_get_str(h, kTok, api_token_, &n);
    const bool token_missing = token_rc == ESP_ERR_NVS_NOT_FOUND;
    if (token_rc != ESP_OK || n != sizeof(api_token_)) {
        api_token_[0] = '\0';
        if (!token_missing) {
            ESP_LOGW(TAG, "API token unreadable");
        }
    }
    uint32_t ttl = 0;
    const esp_err_t ttl_rc = nvs_get_u32(h, kTtl, &ttl);
    if (ttl_rc == ESP_OK) {
        if (ttl < kSessTtlMinSec) {
            ttl = kSessTtlMinSec;
        }
        if (ttl > kSessTtlMaxSec) {
            ttl = kSessTtlMaxSec;
        }
        sess_ttl_sec_.store(ttl, std::memory_order_relaxed);
    } else if (ttl_rc != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "session TTL unreadable");
        sess_ttl_sec_.store(kSessTtlMinSec, std::memory_order_relaxed);
    }

    PasswordRecord rec{};
    const PwRead pw = read_password(h, &rec);
    const PwRead read = pw == PwRead::Absent ? read_legacy_password(h, &rec) : pw;
    nvs_close(h);
    if (read == PwRead::Corrupt) {
        password_corrupt_ = true;
        ESP_LOGW(TAG, "password record unreadable, legacy keys left untouched");
    } else if (read == PwRead::Ready) {
        memcpy(salt_, rec.salt, sizeof(salt_));
        memcpy(hash_, rec.hash, sizeof(hash_));
        hash_ok_ = true;
        if (pw == PwRead::Ready || storePassword(salt_, hash_)) {
            eraseLegacyPassword();
        } else {
            ESP_LOGW(TAG, "password migration not stored, legacy keys kept");
        }
    }
    return token_missing;
}

bool HttpAuth::storePassword(const uint8_t *salt, const uint8_t *hash) const
{
    if (!salt || !hash) {
        return false;
    }
    PasswordRecord rec{};
    memcpy(rec.salt, salt, sizeof(rec.salt));
    memcpy(rec.hash, hash, sizeof(rec.hash));
    nvs_handle_t h{};
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open fail");
        return false;
    }
    const bool ok = nvs_set_blob(h, kPw, &rec, sizeof(rec)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

void HttpAuth::eraseLegacyPassword() const
{
    nvs_handle_t h{};
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "legacy password keys not erased");
        return;
    }
    bool ok = true;
    bool changed = false;
    for (const char *key : {kPass, kSalt, kHash}) {
        const esp_err_t erased = nvs_erase_key(h, key);
        changed |= erased == ESP_OK;
        ok &= erased == ESP_OK || erased == ESP_ERR_NVS_NOT_FOUND;
    }
    if (changed) {
        ok &= nvs_commit(h) == ESP_OK;
    }
    if (!ok) {
        ESP_LOGW(TAG, "legacy password keys not erased");
    }
    nvs_close(h);
}

bool HttpAuth::storeToken(const char *token) const
{
    if (!token) {
        return false;
    }
    nvs_handle_t h{};
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open fail");
        return false;
    }
    const bool ok = nvs_set_str(h, kTok, token) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool HttpAuth::storeTtl(uint32_t sec) const
{
    nvs_handle_t h{};
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open fail");
        return false;
    }
    const bool ok = nvs_set_u32(h, kTtl, sec) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool HttpAuth::begin()
{
    if (mu_) {
        return true;
    }
    mu_ = xSemaphoreCreateMutex();
    if (!mu_) {
        ESP_LOGE(TAG, "auth mutex allocation failed");
        return false;
    }
    const bool token_missing = load();
    if (password_corrupt_) {
        ESP_LOGW(TAG, "password record corrupt, factory password not sealed");
    } else if (!hash_ok_) {
        char plain[kPassMax] = {};
        nvs_handle_t h{};
        esp_err_t rc = nvs_open(kNs, NVS_READONLY, &h);
        if (rc == ESP_OK) {
            size_t n = sizeof(plain);
            rc = nvs_get_str(h, kPass, plain, &n);
            nvs_close(h);
        }
        if (rc == ESP_ERR_NVS_NOT_FOUND) {
            snprintf(plain, sizeof(plain), "admin");
        }
        if (rc == ESP_OK || rc == ESP_ERR_NVS_NOT_FOUND) {
            sealPlain(plain);
        } else {
            ESP_LOGW(TAG, "legacy password unreadable");
        }
        memset(plain, 0, sizeof(plain));
    }
    if (token_missing) {
        char minted[kTokenLen + 1];
        fillAlnum(minted, kTokenLen);
        if (!storeToken(minted)) {
            ESP_LOGW(TAG, "API token not stored");
        } else {
            memcpy(api_token_, minted, sizeof(api_token_));
            ESP_LOGI(TAG, "API token minted");
        }
    }
    clearSession();
    clearNonce();
    ESP_LOGI(TAG, "auth ready user=%s ttl=%us", user_,
             static_cast<unsigned>(sess_ttl_sec_.load(std::memory_order_relaxed)));
    return true;
}

bool HttpAuth::fromPage(httpd_req_t *req) const
{
    if (!req) {
        return false;
    }
    char mark[8] = {};
    if (httpd_req_get_hdr_value_str(req, "X-Esp-Client", mark, sizeof(mark)) != ESP_OK) {
        return false;
    }
    return strcmp(mark, "ui") == 0;
}

bool HttpAuth::cookieEqualsLocked(httpd_req_t *req) const
{
    if (!req || sess_[0] == '\0') {
        return false;
    }
    char cookie[kSessLen + 8] = {};
    size_t sz = sizeof(cookie);
    return httpd_req_get_cookie_val(req, "esp_sess", cookie, &sz) == ESP_OK &&
           constEq(cookie, sess_);
}

bool HttpAuth::cookieEquals(httpd_req_t *req) const
{
    const AuthLock lock(mu_);
    return lock && cookieEqualsLocked(req);
}

bool HttpAuth::cookieMatches(httpd_req_t *req) const
{
    const AuthLock lock(mu_);
    return lock && sessionValid() && cookieEqualsLocked(req);
}

bool HttpAuth::operatorSessionLocked(httpd_req_t *req) const
{
    return fromPage(req) && sessionValid() && cookieEqualsLocked(req);
}

bool HttpAuth::operatorSession(httpd_req_t *req, bool slide)
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req)) {
        return false;
    }
    if (slide) {
        touchSession();
    }
    return true;
}

bool HttpAuth::snapshotSession(httpd_req_t *req, char *out, size_t cap) const
{
    const AuthLock lock(mu_);
    if (!lock || !out || cap < kSessLen + 1 || !operatorSessionLocked(req)) {
        return false;
    }
    memcpy(out, sess_, sizeof(sess_));
    return true;
}

bool HttpAuth::sessionMatchesSnapshot(const char *snap) const
{
    const AuthLock lock(mu_);
    return lock && snap && sessionValid() && constEq(snap, sess_);
}

AuthWrite HttpAuth::operatorToken(httpd_req_t *req, char *out, size_t cap) const
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req)) {
        return AuthWrite::Rejected;
    }
    if (!out || cap < kTokenLen + 1 || api_token_[0] == '\0') {
        return AuthWrite::StoreFailed;
    }
    memcpy(out, api_token_, sizeof(api_token_));
    return AuthWrite::Applied;
}

bool HttpAuth::snapshotApiToken(httpd_req_t *req, char *out, size_t cap) const
{
    const AuthLock lock(mu_);
    if (!lock || !out || cap < kTokenLen + 1 || !bearerMatchesLocked(req)) {
        return false;
    }
    memcpy(out, api_token_, sizeof(api_token_));
    return true;
}

bool HttpAuth::apiTokenMatchesSnapshot(const char *snap) const
{
    const AuthLock lock(mu_);
    return lock && snap && api_token_[0] != '\0' && constEq(snap, api_token_);
}

bool HttpAuth::bearerMatchesLocked(httpd_req_t *req, bool *present) const
{
    char hdr[96] = {};
    const esp_err_t rc = req
        ? httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) : ESP_FAIL;
    if (present) {
        *present = rc == ESP_OK || rc == ESP_ERR_HTTPD_RESULT_TRUNC;
    }
    return rc == ESP_OK && api_token_[0] != '\0' &&
           strncmp(hdr, "Bearer ", 7) == 0 && constEq(hdr + 7, api_token_);
}

bool HttpAuth::bearerMatches(httpd_req_t *req) const
{
    const AuthLock lock(mu_);
    return lock && bearerMatchesLocked(req);
}

bool HttpAuth::authorized(httpd_req_t *req, bool slide)
{
    const AuthLock lock(mu_);
    if (!lock) {
        return false;
    }
    if (bearerMatchesLocked(req)) {
        return true;
    }
    if (!operatorSessionLocked(req)) {
        return false;
    }
    if (slide) {
        touchSession();
    }
    return true;
}

bool HttpAuth::challenge(char *salt_hex, size_t salt_cap, char *nonce_hex, size_t nonce_cap,
                         char *newsalt_hex, size_t newsalt_cap)
{
    const AuthLock lock(mu_);
    const size_t hex_cap = 2 * kSaltLen + 1;
    if (!lock || !hash_ok_ || !salt_hex || !nonce_hex || !newsalt_hex ||
        salt_cap < hex_cap || nonce_cap < hex_cap || newsalt_cap < hex_cap) {
        return false;
    }
    esp_fill_random(nonce_, sizeof(nonce_));
    esp_fill_random(newsalt_, sizeof(newsalt_));
    nonce_us_ = esp_timer_get_time();
    nonce_arm_ = true;
    rawToHex(salt_, sizeof(salt_), salt_hex, salt_cap);
    rawToHex(nonce_, sizeof(nonce_), nonce_hex, nonce_cap);
    rawToHex(newsalt_, sizeof(newsalt_), newsalt_hex, newsalt_cap);
    return salt_hex[0] != '\0' && nonce_hex[0] != '\0' && newsalt_hex[0] != '\0';
}

bool HttpAuth::login(const char *user, const char *proof_hex, char *sess_out, size_t sess_cap)
{
    const AuthLock lock(mu_);
    if (!lock || !sess_out || sess_cap < sizeof(sess_) || !user || user[0] == '\0' ||
        !consumeProof(proof_hex) || !constEq(user, user_)) {
        return false;
    }
    mintSession();
    memcpy(sess_out, sess_, sizeof(sess_));
    return true;
}

void HttpAuth::endSession()
{
    if (sess_[0] != '\0') {
        end_.note();
    }
    clearSession();
}

bool HttpAuth::logout(httpd_req_t *req)
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req)) {
        return false;
    }
    endSession();
    return true;
}

void HttpAuth::expireIdle()
{
    const AuthLock lock(mu_);
    if (lock && sess_[0] != '\0' && !sessionValid()) {
        ESP_LOGW(TAG, "session end age=%llds ttl=%us",
                 static_cast<long long>((esp_timer_get_time() - sess_touch_us_) / 1000000LL),
                 static_cast<unsigned>(sess_ttl_sec_.load(std::memory_order_relaxed)));
        endSession();
    }
}

bool HttpAuth::takeSessionEnd()
{
    const AuthLock lock(mu_);
    return lock && end_.take();
}

bool HttpAuth::sessionEndPending() const
{
    const AuthLock lock(mu_);
    return lock && end_.isPending();
}

bool HttpAuth::motionAdmit(httpd_req_t *req) const
{
    const AuthLock lock(mu_);
    if (!lock || end_.isPending()) {
        return false;
    }
    if (!req) {
        return true;
    }
    bool presented_bearer = false;
    const bool valid_bearer = bearerMatchesLocked(req, &presented_bearer);
    return presented_bearer ? valid_bearer : operatorSessionLocked(req);
}

bool HttpAuth::applyPassword(const uint8_t *salt, const uint8_t *hash)
{
    if (!storePassword(salt, hash)) {
        return false;
    }
    memcpy(salt_, salt, sizeof(salt_));
    memcpy(hash_, hash, sizeof(hash_));
    hash_ok_ = true;
    password_corrupt_ = false;
    return true;
}

bool HttpAuth::resetPassword()
{
    const AuthLock lock(mu_);
    if (!lock) {
        return false;
    }
    PasswordRecord next{};
    esp_fill_random(next.salt, sizeof(next.salt));
    static const char kFactory[] = "admin";
    const bool ok = sha256Cat(next.salt, sizeof(next.salt),
                              reinterpret_cast<const uint8_t *>(kFactory),
                              sizeof(kFactory) - 1, next.hash) &&
                    applyPassword(next.salt, next.hash);
    if (!ok) {
        ESP_LOGW(TAG, "password reset failed");
        return false;
    }
    endSession();
    clearNonce();
    eraseLegacyPassword();
    ESP_LOGI(TAG, "password reset to factory");
    return true;
}

AuthWrite HttpAuth::setPassword(httpd_req_t *req, const char *proof_hex, const char *new_hash_hex)
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req)) {
        return AuthWrite::Rejected;
    }
    PasswordRecord next{};
    memcpy(next.salt, newsalt_, sizeof(next.salt));
    if (!consumeProof(proof_hex) || !hexToRaw(new_hash_hex, next.hash, sizeof(next.hash))) {
        return AuthWrite::Rejected;
    }
    return applyPassword(next.salt, next.hash) ? AuthWrite::Applied : AuthWrite::StoreFailed;
}

AuthWrite HttpAuth::reissueToken(httpd_req_t *req, char *out, size_t cap)
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req)) {
        return AuthWrite::Rejected;
    }
    if (!out || cap < sizeof(api_token_)) {
        return AuthWrite::StoreFailed;
    }
    char next[kTokenLen + 1];
    bool differ = false;
    for (int i = 0; i < 8; ++i) {
        fillAlnum(next, kTokenLen);
        if (!constEq(next, api_token_)) {
            differ = true;
            break;
        }
    }
    if (!differ || !storeToken(next)) {
        return AuthWrite::StoreFailed;
    }
    memcpy(api_token_, next, sizeof(api_token_));
    memcpy(out, next, sizeof(next));
    return AuthWrite::Applied;
}

AuthWrite HttpAuth::setSessionTtlSec(httpd_req_t *req, uint32_t sec)
{
    const AuthLock lock(mu_);
    if (!lock || !operatorSessionLocked(req) || sec < kSessTtlMinSec || sec > kSessTtlMaxSec) {
        return AuthWrite::Rejected;
    }
    if (sec != sess_ttl_sec_.load(std::memory_order_relaxed)) {
        if (!storeTtl(sec)) {
            return AuthWrite::StoreFailed;
        }
        // Запрос уже прошёл допуск. Учитываем его активность до применения нового TTL.
        touchSession();
        sess_ttl_sec_.store(sec, std::memory_order_relaxed);
    }
    return AuthWrite::Applied;
}
