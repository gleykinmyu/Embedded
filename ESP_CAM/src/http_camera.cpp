#include "http_camera.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "device_guard.hpp"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_body.h"
#include "http_camera_core.hpp"
#include "http_device.h"
#include "http_gate.h"
#include "http_reply.h"
#include "http_status.h"
#include "ota_busy.h"
#include "ph350_ctrl.h"

namespace {

using camera_api::Command;
using camera_api::ModelView;

constexpr const char kApiPrefix[] = "/api/camera/";
constexpr const char kOsdPrefix[] = "osd/";

bool bus_allowed(httpd_req_t *req, esp_err_t *sent)
{
    if (http_ota_busy()) {
        *sent = http_send_error(req, HttpError::OtaBusy, "ota busy");
        return false;
    }
    return true;
}

/** Хвост пути после /api/camera/ без query. false — путь чужой или не влез. */
bool camera_tail(httpd_req_t *req, char *out, size_t cap)
{
    if (!req || !req->uri || !out || cap == 0) {
        return false;
    }
    const size_t pre = sizeof(kApiPrefix) - 1;
    if (std::strncmp(req->uri, kApiPrefix, pre) != 0) {
        return false;
    }
    const char *tail = req->uri + pre;
    const char *query = std::strchr(tail, '?');
    const size_t n = query ? static_cast<size_t>(query - tail) : std::strlen(tail);
    if (n + 1 > cap) {
        return false;
    }
    std::memcpy(out, tail, n);
    out[n] = '\0';
    return true;
}

const char *query_of(httpd_req_t *req)
{
    if (!req || !req->uri) {
        return "";
    }
    const char *q = std::strchr(req->uri, '?');
    return q ? q + 1 : "";
}

/** Модель, флаги и поколение объектов, взятые одним захватом замка. Шины нет. */
struct Snapshot {
    ccam::devices::CameraModelId model{ccam::devices::CameraModelId::E650};
    ccam::devices::CamCaps caps{};
    int gain_min{0};
    int gain_max{0};
    uint32_t epoch{0};
};

Snapshot take_snapshot(Ph350Ctrl *ctrl)
{
    Snapshot s;
    Ph350Ctrl::DeviceLock dev(*ctrl);
    s.model = ctrl->camModel();
    s.caps = ctrl->camCaps();
    s.gain_min = ctrl->cam().gainRange().min_db;
    s.gain_max = ctrl->cam().gainRange().max_db;
    s.epoch = ctrl->deviceEpoch();
    return s;
}

/** Передатчик камеры выключен (голова без CamTX): шины нет, 503 camera_unavailable. */
bool camera_up(httpd_req_t *req, Ph350Ctrl *ctrl, esp_err_t *sent)
{
    Ph350Ctrl::HealthView health;
    ctrl->copyHealth(health);
    if (health.cam_tx) {
        return true;
    }
    *sent = http_send_error(req, HttpError::CameraUnavailable, "camera transmitter is off");
    return false;
}

struct BusResult {
    MotionGate admission{MotionGate::Proceed};
    DeviceGuard guard{DeviceGuard::Ok};
    ccam::Status st{ccam::Status::Ok};
};

/** Один заход под DeviceLock: допуск по поколению и OTA, затем fn(камера). Ответа внутри нет. */
template <class F>
BusResult run_bus(httpd_req_t *req, Caller caller, Ph350Ctrl *ctrl, uint32_t epoch, F &&fn)
{
    BusResult r;
    Ph350Ctrl::DeviceLock dev(*ctrl);
    r.admission = http_bus_admit(req, caller);
    if (r.admission != MotionGate::Proceed) {
        return r;
    }
    r.guard = device_guard(epoch, ctrl->deviceEpoch(), http_ota_busy());
    if (r.guard == DeviceGuard::Ok) {
        r.st = fn(ctrl->cam());
    }
    return r;
}

/** true — можно отвечать успехом. Иначе ответ отправлен, результат в *sent. */
bool bus_ok(httpd_req_t *req, const BusResult &r, esp_err_t *sent)
{
    if (!http_bus_ok(req, r.admission, sent)) {
        return false;
    }
    if (r.guard == DeviceGuard::OtaBusy) {
        *sent = http_send_error(req, HttpError::OtaBusy, "ota busy");
        return false;
    }
    if (r.guard == DeviceGuard::EpochChanged) {
        *sent = http_send_error(req, HttpError::CameraUnavailable, "camera changed");
        return false;
    }
    if (r.st != ccam::Status::Ok) {
        *sent = http_send_device_failure(req, r.st, nullptr);
        return false;
    }
    return true;
}

esp_err_t send_invalid(httpd_req_t *req, const char *field)
{
    if (field && field[0]) {
        char details[64];
        const int n = std::snprintf(details, sizeof(details), "{\"field\":\"%s\"}", field);
        if (n > 0 && static_cast<size_t>(n) < sizeof(details)) {
            return http_send_error_details(req, HttpError::InvalidParameter, "invalid parameter", details);
        }
    }
    return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
}

/** Ack: клавиши меню и образцы баланса. send + ACK камеры проверен в waitAck. */
esp_err_t finish_ack(httpd_req_t *req, Caller caller)
{
    return http_finish_ok(req, caller, "{\"delivery\":\"acknowledged\"}");
}

bool osd_name_of(httpd_req_t *req, char *out, size_t cap)
{
    char tail[HTTPD_MAX_URI_LEN + 1];
    if (!camera_tail(req, tail, sizeof(tail))) {
        return false;
    }
    const size_t pre = sizeof(kOsdPrefix) - 1;
    if (std::strncmp(tail, kOsdPrefix, pre) != 0) {
        return false;
    }
    const size_t n = std::strlen(tail + pre);
    if (n == 0 || n + 1 > cap) {
        return false;
    }
    std::memcpy(out, tail + pre, n + 1);
    return true;
}

esp_err_t send_chunk(httpd_req_t *req, const char *data, size_t n)
{
    return httpd_resp_send_chunk(req, data, static_cast<ssize_t>(n));
}

} // namespace

esp_err_t http_camera_get_catalog(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    char *json = static_cast<char *>(std::malloc(camera_api::kCatalogBuf));
    if (!json) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    const size_t n = camera_api::renderCatalog(snap.model, snap.caps, json, camera_api::kCatalogBuf);
    if (n == 0) {
        std::free(json);
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    const esp_err_t rc = http_finish_ok(req, caller, json);
    std::free(json);
    return rc;
}

esp_err_t http_camera_get_osd_catalog(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    char *item = static_cast<char *>(std::malloc(camera_api::kOsdItemBuf));
    if (!item) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    /* Каталог идёт чанками: один буфер на весь список не нужен. Каждый элемент заранее
     * проверен тестом на kOsdItemBuf, так что отказ после первого чанка — не штатный путь. */
    if (caller == Caller::Operator) {
        http_slide_operator(req);
    }
    httpd_resp_set_status(req, "200 OK");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    static const char head[] = "{\"ok\":true,\"data\":{\"items\":[";
    esp_err_t rc = send_chunk(req, head, sizeof(head) - 1);
    const size_t count = camera_api::osdItemCount();
    for (size_t i = 0; i < count && rc == ESP_OK; ++i) {
        const size_t n = camera_api::renderOsdItem(snap.model, i, item, camera_api::kOsdItemBuf);
        if (n == 0) {
            rc = ESP_FAIL;
            break;
        }
        if (i > 0) {
            rc = send_chunk(req, ",", 1);
        }
        if (rc == ESP_OK) {
            rc = send_chunk(req, item, n);
        }
    }
    std::free(item);
    if (rc == ESP_OK) {
        static const char tail[] = "]}}";
        rc = send_chunk(req, tail, sizeof(tail) - 1);
    }
    if (rc != ESP_OK) {
        (void)httpd_resp_send_chunk(req, nullptr, 0);
        return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t http_camera_get_values(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    camera_api::ValuesQuery query;
    if (!camera_api::parseValuesQuery(query_of(req), &query)) {
        return send_invalid(req, nullptr);
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    /* Без передатчика каждый запрос ушёл бы в таймаут: до первого байта потока — 503 JSON. */
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }

    if (caller == Caller::Operator) {
        http_slide_operator(req);
    }
    HttpCallerPin pin{};
    if (!http_pin_caller(req, caller, &pin)) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    httpd_resp_set_status(req, "200 OK");
    httpd_resp_set_type(req, "application/x-ndjson");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");

    char line[320];
    auto emit = [&](size_t n) -> bool { return n > 0 && send_chunk(req, line, n) == ESP_OK; };
    auto abort_stream = [&]() -> esp_err_t {
        http_caller_pin_wipe(&pin);
        (void)httpd_resp_send_chunk(req, nullptr, 0);
        return ESP_FAIL;
    };
    auto close_stream = [&](bool complete, camera_api::EndReason reason) -> esp_err_t {
        if (!emit(camera_api::renderEndLine(complete, reason, line, sizeof(line)))) {
            return abort_stream();
        }
        http_caller_pin_wipe(&pin);
        return httpd_resp_send_chunk(req, nullptr, 0);
    };

    if (!emit(camera_api::renderStartLine(query.scope, snap.model, line, sizeof(line)))) {
        return abort_stream();
    }

    camera_api::ValueStream stream(snap.model, snap.caps, query.scope, &query.filter);
    size_t index = 0;
    bool do_emit = false;
    bool phase_changed = false;
    camera_api::Phase phase = camera_api::Phase::Primary;
    while (stream.next(&index, &do_emit, &phase, &phase_changed)) {
        Ph350Ctrl::HealthView health;
        ctrl->copyHealth(health);
        if (!health.cam_tx) {
            return close_stream(false, camera_api::EndReason::CameraUnavailable);
        }

        camera_api::Sample sample;
        DeviceGuard guard = DeviceGuard::Ok;
        bool authorized;
        {
            Ph350Ctrl::DeviceLock dev(*ctrl);
            authorized = http_caller_pinned(req, &pin);
            guard = device_guard(snap.epoch, ctrl->deviceEpoch(), http_ota_busy());
            if (authorized && guard == DeviceGuard::Ok) {
                stream.read(ctrl->cam(), index, &sample);
            }
        }
        if (!authorized) {
            return abort_stream();
        }
        if (guard != DeviceGuard::Ok) {
            return close_stream(false, camera_api::EndReason::CameraUnavailable);
        }
        if (do_emit) {
            if (phase_changed && !emit(camera_api::renderPhaseLine(phase, line, sizeof(line)))) {
                return abort_stream();
            }
            if (!emit(camera_api::renderSampleLine(sample, line, sizeof(line)))) {
                return abort_stream();
            }
        }
        if (stream.linkFailed()) {
            return close_stream(false, stream.failReason());
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return close_stream(true, camera_api::EndReason::None);
}

namespace {

/** model и version: один запрос к камере, ответ — {"<key>": "<text>"}. */
esp_err_t get_identity(httpd_req_t *req, bool version)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    char text[24] = {};
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return version ? cam.requestSoftwareVersion(text, sizeof(text)) : cam.requestModel(text, sizeof(text));
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    char data[96];
    if (camera_api::renderStringField(version ? "version" : "name", text, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

} // namespace

esp_err_t http_camera_get_model(httpd_req_t *req)
{
    return get_identity(req, false);
}

esp_err_t http_camera_get_version(httpd_req_t *req)
{
    return get_identity(req, true);
}

esp_err_t http_camera_get_osd(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    char name[40];
    if (!osd_name_of(req, name, sizeof(name)) || !ccam::devices::osdParamByKey(name)) {
        return http_send_error(req, HttpError::NotFound, "not found");
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    char token[17] = {};
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return camera_api::readOsdToken(cam, name, token);
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    char data[128];
    const int n = std::snprintf(data, sizeof(data), "{\"name\":\"%s\",\"value\":\"%s\"}", name, token);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(data)) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_camera_put_osd(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    char name[40];
    if (!osd_name_of(req, name, sizeof(name)) || !ccam::devices::osdParamByKey(name)) {
        return http_send_error(req, HttpError::NotFound, "not found");
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    char token[17] = {};
    const bool shaped = camera_api::parseOsdWrite(body.root, token);
    http_body_free(&body);
    if (!shaped) {
        return send_invalid(req, "value");
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    char canon[3] = {};
    if (!camera_api::osdTokenValid(name, snap.model, token, canon)) {
        return send_invalid(req, "value");
    }
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return ccam::devices::setOsdParam(cam, name, canon);
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    char data[128];
    const int n = std::snprintf(data, sizeof(data), "{\"name\":\"%s\",\"value\":\"%s\"}", name, canon);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(data)) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_camera_put_menu(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    bool open = false;
    const bool valid = camera_api::parseMenuOpen(body.root, &open);
    http_body_free(&body);
    if (!valid) {
        return send_invalid(req, "open");
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return cam.setMenuOnOff(open ? ccam::Switch::On : ccam::Switch::Off);
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    return http_finish_ok(req, caller, open ? "{\"open\":true}" : "{\"open\":false}");
}

esp_err_t http_camera_post_menu_key(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    camera_api::MenuKeyId key = camera_api::MenuKeyId::Enter;
    const bool valid = camera_api::parseMenuKey(body.root, &key);
    http_body_free(&body);
    if (!valid) {
        return send_invalid(req, "key");
    }
    /* x-capability-when: только left и right требуют menu_left_right. */
    if (camera_api::menuKeyNeedsLeftRight(key) &&
        !http_require_cam_cap(req, Cap::MenuLeftRight, "menu_left_right", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return camera_api::pressMenuKey(cam, key);
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    return finish_ack(req, caller);
}

esp_err_t http_camera_write(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    char tail[HTTPD_MAX_URI_LEN + 1];
    const camera_api::WriteSpec *spec = camera_tail(req, tail, sizeof(tail)) ? camera_api::findWrite(tail) : nullptr;
    if (!spec) {
        return http_send_error(req, HttpError::NotFound, "not found");
    }
    if (spec->cap_needed && !http_require_cam_cap(req, spec->cap, spec->cap_key, &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        http_body_free(&body);
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    ModelView view;
    view.model = snap.model;
    view.caps = snap.caps;
    view.gain_min_db = snap.gain_min;
    view.gain_max_db = snap.gain_max;
    Command cmd;
    const camera_api::ParseResult parsed = camera_api::parseWrite(*spec, body.root, view, &cmd);
    http_body_free(&body);
    if (!parsed.ok) {
        return send_invalid(req, parsed.field);
    }
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return camera_api::applyWrite(cam, cmd);
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    char data[112];
    if (camera_api::renderWriteData(cmd, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

namespace {

esp_err_t sample_balance(httpd_req_t *req, bool black)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (black && !http_require_cam_cap(req, Cap::BlackBalance, "black_balance", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    const Snapshot snap = take_snapshot(ctrl);
    if (!camera_up(req, ctrl, &sent)) {
        return sent;
    }
    const BusResult r = run_bus(req, caller, ctrl, snap.epoch, [&](ccam::devices::CameraDeviceBase &cam) {
        return black ? cam.abcBalanceStart() : cam.awcStart();
    });
    if (!bus_ok(req, r, &sent)) {
        return sent;
    }
    return finish_ack(req, caller);
}

} // namespace

esp_err_t http_camera_sample_white(httpd_req_t *req)
{
    return sample_balance(req, false);
}

esp_err_t http_camera_sample_black(httpd_req_t *req)
{
    return sample_balance(req, true);
}
