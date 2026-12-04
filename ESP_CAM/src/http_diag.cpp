#include "http_diag.h"

#include <cstdio>

#include "http_body.h"
#include "http_device.h"
#include "http_diag_core.hpp"
#include "http_gate.h"
#include "http_head_core.hpp"
#include "http_reply.h"
#include "http_status.h"
#include "ph350_ctrl.h"

namespace {

bool bus_allowed(httpd_req_t *req, esp_err_t *sent)
{
    if (http_ota_busy()) {
        *sent = http_send_error(req, HttpError::OtaBusy, "ota busy");
        return false;
    }
    return true;
}

bool raw_allowed(httpd_req_t *req, Caller caller, esp_err_t *sent)
{
    if (!http_raw_allowed(caller)) {
        *sent = http_send_error(req, HttpError::ProtocolDisabled, "protocol disabled");
        return false;
    }
    return true;
}

esp_err_t send_refusal(httpd_req_t *req, head_api::GateVerdict verdict)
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

} // namespace

esp_err_t http_diag_get_exposure(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::ExposureReading, "exposure_reading", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    pt::Exposure ex{};
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().requestExposure(ex);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[64];
    if (diag_api::renderExposure(ex, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_fault(httpd_req_t *req)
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
    uint8_t err = 0;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().requestError(err);
            if (st == ccam::Status::Ok) {
                ctrl->noteHeadFault(err);
            }
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (diag_api::renderFault(err, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_landing(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Landing, "landing", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    ccam::LandingMode mode = ccam::LandingMode::Just;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().requestLandingMode(mode);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (diag_api::renderLanding(mode, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_head_version(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::HeadVersion, "head_version", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    char ver[ccam::kPtFrameMax] = {};
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().requestSoftwareVersion(ver, sizeof(ver));
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[6 * ccam::kPtFrameMax + 20];
    if (diag_api::renderVersion(ver, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_heater(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Heater, "heater", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    uint8_t value = 0;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().queryHeaterStatus(value);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (diag_api::renderStatusByte(value, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_defroster(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Defroster, "defroster", &sent)) {
        return sent;
    }
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    uint8_t value = 0;
    ccam::Status st = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            st = ctrl->pt().queryDefrosterStatus(value);
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[24];
    if (diag_api::renderStatusByte(value, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_get_protocol_access(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    char data[32];
    const RawAccess live = http_raw_access();
    diag_api::ProtocolAccessMode view = diag_api::ProtocolAccessMode::Operator;
    switch (live) {
    case RawAccess::Disabled:
        view = diag_api::ProtocolAccessMode::Disabled;
        break;
    case RawAccess::All:
        view = diag_api::ProtocolAccessMode::All;
        break;
    case RawAccess::Operator:
    default:
        break;
    }
    if (diag_api::renderProtocolAccess(view, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_put_protocol_access(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    if (!http_operator(req)) {
        if (req && req->user_ctx && static_cast<HttpStatus *>(req->user_ctx)->auth().bearerMatches(req)) {
            return http_send_error(req, HttpError::Forbidden, "forbidden");
        }
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    }
  HttpBody body{};
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    diag_api::ProtocolAccessBody cmd{};
    if (!diag_api::parseProtocolAccess(body.root, &cmd)) {
        http_body_free(&body);
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    http_body_free(&body);
    RawAccess next = RawAccess::Operator;
    switch (cmd.access) {
    case diag_api::ProtocolAccessMode::Disabled:
        next = RawAccess::Disabled;
        break;
    case diag_api::ProtocolAccessMode::All:
        next = RawAccess::All;
        break;
    case diag_api::ProtocolAccessMode::Operator:
    default:
        break;
    }
    http_set_raw_access(next);
    if (!http_operator(req)) {
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    }
    if (!http_persist_raw_access(next)) {
        return http_send_error(req, HttpError::Internal, "protocol access persistence failed");
    }
    char data[32];
    if (diag_api::renderProtocolAccess(cmd.access, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    http_slide_operator(req);
    return http_finish_ok(req, Caller::Operator, data);
}

esp_err_t http_diag_post_head_frame(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!raw_allowed(req, caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    HttpBody body{};
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    diag_api::HeadFrameBody frame{};
    if (!diag_api::parseHeadFrame(body.root, &frame)) {
        http_body_free(&body);
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    http_body_free(&body);
    if (diag_api::isBlockedVelocityHeadFrame(frame.command,
                                           frame.has_payload ? frame.payload : nullptr)) {
        return http_send_error_details(req, HttpError::InvalidParameter, "invalid parameter",
                                       "{\"field\":\"command\"}");
    }
    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    diag_api::FrameResult result{};
    ccam::Status st = ccam::Status::Ok;
    head_api::GateVerdict verdict{};
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = head_api::verdictOfGate(gate, detail);
        if (verdict.kind != head_api::Refusal::None) {
            st = ccam::Status::Ok;
        } else {
            auto &head = ctrl->pt();
            const char *payload = frame.has_payload ? frame.payload : nullptr;
            if (frame.await_reply) {
                uint8_t rx[ccam::kPtFrameMax] = {};
                size_t n = 0;
                st = head.transactCommand(frame.command, payload, rx, sizeof(rx), &n);
                if (st == ccam::Status::Ok) {
                    diag_api::formatReplyAscii(rx, n, result.reply, sizeof(result.reply));
                }
            } else {
                st = head.sendCommand(frame.command, payload);
            }
            ctrl->notePossiblePresetMotion(st == ccam::Status::Buffer ? ccam::Status::Io : st);
        }
    }
    if (verdict.kind != head_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[diag_api::kFrameReplyJsonCapacity];
    if (diag_api::renderFrameReply(result, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_diag_post_camera_frame(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!raw_allowed(req, caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    HttpBody body{};
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    diag_api::CameraFrameBody frame{};
    if (!diag_api::parseCameraFrame(body.root, &frame)) {
        http_body_free(&body);
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    http_body_free(&body);
    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    diag_api::FrameResult result{};
    ccam::Status st = ccam::Status::Ok;
    head_api::GateVerdict verdict{};
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = head_api::verdictOfGate(gate, detail);
        if (verdict.kind == head_api::Refusal::None) {
            auto &cam = ctrl->cam();
            const char *payload = frame.has_payload ? frame.payload : nullptr;
            if (payload) {
                st = cam.sendRaw(frame.command, payload);
            } else if (frame.await_reply) {
                st = cam.requestRaw(frame.command, result.reply, sizeof(result.reply));
            } else {
                st = cam.triggerRaw(frame.command);
            }
        }
    }
    if (verdict.kind != head_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (st != ccam::Status::Ok) {
        return http_send_device_failure(req, st, nullptr);
    }
    char data[diag_api::kFrameReplyJsonCapacity];
    if (diag_api::renderFrameReply(result, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}