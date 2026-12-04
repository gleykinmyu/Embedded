#include "http_head.h"

#include <cstdio>
#include <cstring>

#include "esp_http_server.h"
#include "http_body.h"
#include "http_device.h"
#include "http_gate.h"
#include "http_head_core.hpp"
#include "http_reply.h"
#include "http_status.h"
#include "ota_busy.h"
#include "ph350_ctrl.h"

namespace {

esp_err_t send_refusal(httpd_req_t *req, const head_api::GateVerdict &verdict)
{
    switch (verdict.kind) {
    case head_api::Refusal::OtaBusy:
        return http_send_error(req, HttpError::OtaBusy, "ota busy");
    case head_api::Refusal::Unauthorized:
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    case head_api::Refusal::Device:
        return http_send_device_failure(req, verdict.status, nullptr);
    case head_api::Refusal::None:
    default:
        break;
    }
    return http_send_error(req, HttpError::Internal, "internal");
}

bool bus_allowed(httpd_req_t *req, esp_err_t *sent)
{
    if (http_ota_busy()) {
        *sent = http_send_error(req, HttpError::OtaBusy, "ota busy");
        return false;
    }
    return true;
}

const char *query_of(httpd_req_t *req)
{
    if (req == nullptr || req->uri == nullptr) {
        return "";
    }
    const char *q = std::strchr(req->uri, '?');
    return q ? q + 1 : "";
}

} // namespace

esp_err_t http_get_aim(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }

    head_api::AimViewKind view = head_api::AimViewKind::Control;
    bool bad_view = false;
    if (!head_api::parseAimViewQuery(query_of(req), &view, &bad_view) || bad_view) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    const Cap cap = view == head_api::AimViewKind::Control ? Cap::AimControl : Cap::AimDisplayed;
    const char *cap_key = view == head_api::AimViewKind::Control ? "aim_control" : "aim_displayed";
    if (!http_require_head_cap(req, cap, cap_key, &sent)) {
        return sent;
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    uint16_t pan = 0;
    uint16_t tilt = 0;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            auto &head = ctrl->pt();
            pt::Position pos{};
            st = view == head_api::AimViewKind::Control ? head.requestPosition(pos)
                                                        : head.requestPositionDisplay(pos);
            if (st == ccam::Status::Ok) {
                pan = pos.pt.pan;
                tilt = pos.pt.tilt;
            }
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[48];
    if (head_api::renderAimReading(view, pan, tilt, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_aim(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::AbsoluteAim, "absolute_aim", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::AimTarget target;
    const bool valid = head_api::parseAimTarget(body.root, &target);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    head_api::GateVerdict verdict;
    ccam::Status st = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = head_api::verdictOfGate(gate, detail);
        if (verdict.kind == head_api::Refusal::None) {
            st = ctrl->setAbsoluteAim(target.pan, target.tilt);
        }
    }
    if (verdict.kind != head_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[48];
    if (head_api::renderAimTarget(target, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_get_optics(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Optics, "optics", &sent)) {
        return sent;
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    head_api::OpticsReading reading{};
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            auto &head = ctrl->pt();
            st = head.getZoom(reading.zoom);
            if (st == ccam::Status::Ok) {
                st = head.getFocus(reading.focus);
            }
            if (st == ccam::Status::Ok) {
                st = head.getIris(reading.iris);
            }
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[64];
    if (head_api::renderOpticsReading(reading, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_patch_optics(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Optics, "optics", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::OpticsTarget target;
    const bool valid = head_api::parseOpticsTarget(body.root, &target);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    head_api::GateVerdict verdict;
    head_api::OpticsPatchOutcome outcome;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = head_api::verdictOfGate(gate, detail);
        if (verdict.kind == head_api::Refusal::None) {
            auto &head = ctrl->pt();
            outcome = head_api::applyOpticsPatch(
                target,
                [&] {
                    ccam::Status halt = ccam::Status::Ok;
                    if (target.zoom) {
                        halt = ctrl->stopAxis(pt::Axis::Zoom);
                    }
                    if (halt == ccam::Status::Ok && target.focus) {
                        halt = ctrl->stopAxis(pt::Axis::Focus);
                    }
                    return halt;
                },
                [&](uint16_t v) { return ctrl->setAbsoluteZoom(v); },
                [&](uint16_t v) { return head.setFocus(v); },
                [&](uint16_t v) { return head.setIris(v); });
        }
    }
    if (verdict.kind != head_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (outcome.status != ccam::Status::Ok) {
        char details[96];
        const size_t n = head_api::renderOpticsPatchDetails(outcome, details, sizeof(details));
        return http_send_device_failure(req, outcome.status, n > 0 ? details : nullptr);
    }
    char data[80];
    if (head_api::renderOpticsTarget(target, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_optics_position_control(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::PresetOptions, "preset_options", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::EnabledBody enabled;
    const bool valid = head_api::parseEnabled(body.root, &enabled);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().setLensCtrl(enabled.enabled ? ccam::Switch::On : ccam::Switch::Off);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[32];
    if (head_api::renderEnabled(enabled.enabled, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_get_presets(httpd_req_t *req)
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

    bool occupied[100] = {};
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    bool supports_map = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supports_map = http_head_cap(ctrl->ptCaps(), Cap::PresetMap);
        if (gate == MotionGate::Proceed && supports_map) {
            auto *ipt = static_cast<ccam::devices::IntegratedPtzBase *>(&ctrl->pt());
            st = ipt->requestPresetMap(occupied);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (!supports_map) {
        http_send_unsupported(req, "preset_map", &sent);
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[640];
    if (head_api::renderPresetList(occupied, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_get_presets_latest(httpd_req_t *req)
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

    uint8_t number = 0;
    bool active = false;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            uint8_t p = 0;
            st = ctrl->pt().requestLatestPreset(p);
            if (st == ccam::Status::Ok) {
                ctrl->noteLatestPresetReadback(p);
                number = p;
                active = (p >= 1) && ctrl->atLatest();
            }
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[48];
    if (head_api::renderLatestPreset(number, active, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_post_preset_recall(httpd_req_t *req, uint8_t preset)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }

    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    head_api::GateVerdict verdict;
    ccam::Status recall = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = head_api::verdictOfGate(gate, detail);
        if (verdict.kind == head_api::Refusal::None) {
            recall = ctrl->recallPreset(preset);
        }
    }
    if (verdict.kind != head_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (recall != ccam::Status::Ok) {
        return http_send_device_failure(req, recall, nullptr);
    }
    char data[24];
    if (head_api::renderPresetNumber(preset, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_preset_store(httpd_req_t *req, uint8_t preset)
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

    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->storePreset(preset);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (head_api::renderPresetNumber(preset, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_delete_preset(httpd_req_t *req, uint8_t preset)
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

    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->deletePreset(preset);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (head_api::renderPresetNumber(preset, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_preset_travel_path(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::PresetOptions, "preset_options", &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::PresetPathBody path;
    const bool valid = head_api::parsePresetPath(body.root, &path);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().setPresetMode(path.mode);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[32];
    if (head_api::renderPresetPath(path.mode, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_preset_travel_speed(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::PresetOptions, "preset_options", &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::PresetSpeedBody speed;
    const bool valid = head_api::parsePresetSpeed(body.root, &speed);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().setPresetSpeed(speed.speed);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[32];
    if (head_api::renderPresetSpeed(speed.speed, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_preset_travel_table(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::PresetOptions, "preset_options", &sent)) {
        return sent;
    }
    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    head_api::PresetSpeedTableBody table;
    const bool valid = head_api::parsePresetSpeedTable(body.root, &table);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    char hex[4];
    std::snprintf(hex, sizeof(hex), "%03X", table.value & 0xFFFu);
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().setPresetSpeedUnit(hex);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[32];
    if (head_api::renderPresetSpeedTable(table.value, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}