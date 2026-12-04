#include "http_motion.h"

#include "http_device.h"
#include "http_gate.h"
#include "http_motion_core.hpp"
#include "http_reply.h"
#include "http_status.h"
#include "ph350_ctrl.h"

/*
 * Образец REST-операции устройства (описание шагов — в http_device.h).
 * Под DeviceLock только допуск, команды шины и копия результата в локальные структуры.
 */

namespace {

/** Отказ допуска движения. Таблица исходов — motion_api::verdictOfGate. */
esp_err_t send_refusal(httpd_req_t *req, const motion_api::GateVerdict &verdict)
{
    switch (verdict.kind) {
    case motion_api::Refusal::OtaBusy:
        return http_send_error(req, HttpError::OtaBusy, "ota busy");
    case motion_api::Refusal::Unauthorized:
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    case motion_api::Refusal::Device:
        return http_send_device_failure(req, verdict.status, nullptr);
    case motion_api::Refusal::None:
    default:
        break;
    }
    return http_send_error(req, HttpError::Internal, "internal");
}

} // namespace

esp_err_t http_motion_move(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    motion_api::MotionCommand cmd;
    const bool valid = motion_api::parseMotionCommand(body.root, &cmd);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    /* Capability для движения не нужна. Операции с x-capability здесь вызывают
       http_require_head_cap(req, Cap::..., "ключ_из_status", &sent). */

    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    motion_api::GateVerdict verdict;
    motion_api::MotionOutcome outcome;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = motion_api::startsMotion(cmd)
                                    ? owner->admitMotion(req, &detail)
                                    : http_bus_admit(req, caller);
        verdict = motion_api::verdictOfGate(gate, detail);
        if (verdict.kind == motion_api::Refusal::None) {
            outcome = motion_api::applyMotion(
                cmd, [&](pt::Axis axis, int8_t speed, int64_t lease_us) {
                    return ctrl->driveAxis(axis, speed, lease_us);
                });
        }
    }

    if (verdict.kind != motion_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (outcome.status != ccam::Status::Ok) {
        char details[96];
        const size_t n = motion_api::renderMotionDetails(outcome, details, sizeof(details));
        return http_send_device_failure(req, outcome.status, n > 0 ? details : nullptr);
    }
    char data[160];
    if (motion_api::renderMotionAccepted(cmd, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_motion_stop(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    /* Без тела: как logout и reissue, присланное тело не разбирается. Допуск движения
       не вызывается: барьер незавершённой остановки stop как раз снимает. */
    motion_api::StopOutcome outcome;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            outcome = motion_api::runStop(
                false, [&] { return owner->auth().takeSessionEnd(); },
                [&] { return ctrl->haltMotion(); });
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (outcome.status != ccam::Status::Ok) {
        return http_send_device_failure(req, outcome.status, nullptr);
    }
    char data[96];
    if (motion_api::renderStopAccepted(data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_motion_home(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    motion_api::GateVerdict verdict;
    motion_api::HomeResult home;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ccam::Status detail = ccam::Status::Ok;
        const MotionGate gate = owner->admitMotion(req, &detail);
        verdict = motion_api::verdictOfGate(gate, detail);
        if (verdict.kind == motion_api::Refusal::None) {
            home = ctrl->goHome();
        }
    }

    if (verdict.kind != motion_api::Refusal::None) {
        return send_refusal(req, verdict);
    }
    if (home.status != ccam::Status::Ok) {
        return http_send_device_failure(req, home.status, nullptr);
    }
    char data[48];
    if (motion_api::renderAck(home.delivery, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_motion_rate(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    uint8_t rate = 0;
    const bool valid = motion_api::parseRate(body.root, &rate);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }
    if (http_caller(req) != caller) {
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    }
    if (!ctrl->setDefaultRate(rate)) {
        return http_send_error(req, HttpError::Internal, "default rate storage failed");
    }

    char data[32];
    if (motion_api::renderRate(rate, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}
