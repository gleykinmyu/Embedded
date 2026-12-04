#include "http_gate.h"

#include "esp_err.h"
#include "http_auth.h"
#include "http_status.h"
#include "nvs.h"
#include "ota_busy.h"

#include <cstring>

namespace {

HttpAuth *auth_of(httpd_req_t *req)
{
    if (!req || !req->user_ctx) {
        return nullptr;
    }
    return &static_cast<HttpStatus *>(req->user_ctx)->auth();
}

bool authorization_present(httpd_req_t *req)
{
    if (!req) {
        return false;
    }
    char hdr[96] = {};
    const esp_err_t rc = httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr));
    return rc == ESP_OK || rc == ESP_ERR_HTTPD_RESULT_TRUNC;
}

/* Только задача httpd. Мьютекс не нужен, пока нет второго писателя. */
RawAccess g_raw = RawAccess::Operator;

constexpr char kRawNvsNs[] = "ph350";
constexpr char kRawNvsKey[] = "raw_access";

RawAccess raw_from_u8(uint8_t v)
{
    switch (v) {
    case 0:
        return RawAccess::Disabled;
    case 2:
        return RawAccess::All;
    case 1:
    default:
        return RawAccess::Operator;
    }
}

uint8_t raw_to_u8(RawAccess access)
{
    switch (access) {
    case RawAccess::Disabled:
        return 0;
    case RawAccess::All:
        return 2;
    case RawAccess::Operator:
    default:
        return 1;
    }
}

} // namespace

Caller http_caller(httpd_req_t *req)
{
    HttpAuth *auth = auth_of(req);
    if (!auth) {
        return Caller::None;
    }
    if (authorization_present(req)) {
        return auth->bearerMatches(req) ? Caller::Service : Caller::None;
    }
    return auth->operatorSession(req, false) ? Caller::Operator : Caller::None;
}

Caller http_presented(httpd_req_t *req)
{
    HttpAuth *auth = auth_of(req);
    if (!auth) {
        return Caller::None;
    }
    if (auth->operatorSession(req, false)) {
        return Caller::Operator;
    }
    if (auth->bearerMatches(req)) {
        return Caller::Service;
    }
    return Caller::None;
}

bool http_operator(httpd_req_t *req)
{
    HttpAuth *auth = auth_of(req);
    return auth && auth->operatorSession(req, false);
}

void http_slide_operator(httpd_req_t *req)
{
    HttpAuth *auth = auth_of(req);
    if (!auth) {
        return;
    }
    (void)auth->operatorSession(req, true);
}

bool http_ui_client(httpd_req_t *req)
{
    HttpAuth *auth = auth_of(req);
    return auth && auth->fromPage(req);
}

bool http_ota_busy()
{
    return otaIsBusy();
}

RawAccess http_raw_access()
{
    return g_raw;
}

void http_set_raw_access(RawAccess access)
{
    g_raw = access;
}

void http_load_raw_access()
{
    nvs_handle_t h{};
    if (nvs_open(kRawNvsNs, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t v = 1;
    if (nvs_get_u8(h, kRawNvsKey, &v) == ESP_OK) {
        g_raw = raw_from_u8(v);
    }
    nvs_close(h);
}

bool http_persist_raw_access(RawAccess access)
{
    nvs_handle_t h{};
    if (nvs_open(kRawNvsNs, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_u8(h, kRawNvsKey, raw_to_u8(access));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        return false;
    }
    g_raw = access;
    return true;
}

bool http_raw_allowed(Caller caller)
{
    switch (g_raw) {
    case RawAccess::Disabled:
        return false;
    case RawAccess::Operator:
        return caller == Caller::Operator;
    case RawAccess::All:
        return caller == Caller::Operator || caller == Caller::Service;
    }
    return false;
}

bool http_pin_caller(httpd_req_t *req, Caller caller, HttpCallerPin *pin)
{
    if (!pin || caller == Caller::None) {
        return false;
    }
    HttpAuth *auth = auth_of(req);
    if (!auth) {
        return false;
    }
    pin->caller = caller;
    bool ok = false;
    if (caller == Caller::Operator) {
        ok = auth->snapshotSession(req, pin->secret, sizeof(pin->secret));
    } else if (caller == Caller::Service) {
        ok = auth->snapshotApiToken(req, pin->secret, sizeof(pin->secret));
    }
    if (!ok) {
        http_caller_pin_wipe(pin);
    }
    return ok;
}

bool http_caller_pinned(httpd_req_t *req, const HttpCallerPin *pin)
{
    if (!pin || pin->caller == Caller::None || pin->secret[0] == '\0') {
        return false;
    }
    HttpAuth *auth = auth_of(req);
    if (!auth) {
        return false;
    }
    if (pin->caller == Caller::Operator) {
        return auth->sessionMatchesSnapshot(pin->secret);
    }
    if (pin->caller == Caller::Service) {
        return auth->apiTokenMatchesSnapshot(pin->secret);
    }
    return false;
}

void http_caller_pin_wipe(HttpCallerPin *pin)
{
    if (!pin) {
        return;
    }
    pin->caller = Caller::None;
    memset(pin->secret, 0, sizeof(pin->secret));
}
