#include "http_device.h"

#include <cstdio>

#include "http_reply.h"
#include "http_status.h"
#include "ph350_ctrl.h"

HttpStatus *http_owner(httpd_req_t *req)
{
    return req && req->user_ctx ? static_cast<HttpStatus *>(req->user_ctx) : nullptr;
}

Ph350Ctrl *http_ctrl(httpd_req_t *req)
{
    HttpStatus *owner = http_owner(req);
    return owner ? &owner->pt() : nullptr;
}

bool http_require_caller(httpd_req_t *req, Caller *caller, esp_err_t *sent)
{
    const Caller who = http_caller(req);
    if (who == Caller::None) {
        *sent = http_send_error(req, HttpError::Unauthorized, "unauthorized");
        return false;
    }
    *caller = who;
    return true;
}

bool http_require_body(httpd_req_t *req, HttpBody *body, esp_err_t *sent)
{
    char why[48] = {};
    const esp_err_t rd = http_read_object(req, body, why, sizeof(why));
    if (rd == ESP_OK) {
        return true;
    }
    http_body_free(body);
    if (rd == ESP_FAIL || rd == ESP_ERR_NO_MEM || rd == ESP_ERR_INVALID_SIZE ||
        rd == ESP_ERR_NOT_SUPPORTED) {
        const bool mem = rd == ESP_ERR_NO_MEM;
        (void)http_send_error(req, mem ? HttpError::Buffer : HttpError::InvalidParameter,
                              mem ? "response buffer" : (why[0] ? why : "invalid parameter"));
        *sent = ESP_FAIL;
        return false;
    }
    *sent = http_send_error(req, HttpError::InvalidParameter, why[0] ? why : "invalid parameter");
    return false;
}

bool http_send_unsupported(httpd_req_t *req, const char *capability_key, esp_err_t *sent)
{
    char details[96];
    const int n = snprintf(details, sizeof(details), "{\"capability\":\"%s\"}",
                           capability_key ? capability_key : "");
    const bool fit = n > 0 && static_cast<size_t>(n) < sizeof(details);
    *sent = http_send_error_details(req, HttpError::Unsupported, "unsupported", fit ? details : nullptr);
    return false;
}

bool http_require_head_cap(httpd_req_t *req, Cap cap, const char *capability_key, esp_err_t *sent)
{
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        *sent = http_send_error(req, HttpError::Internal, "internal");
        return false;
    }
    ccam::devices::PtCaps caps{};
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        caps = ctrl->ptCaps();
    }
    if (http_head_cap(caps, cap)) {
        return true;
    }
    return http_send_unsupported(req, capability_key, sent);
}

bool http_require_cam_cap(httpd_req_t *req, Cap cap, const char *capability_key, esp_err_t *sent)
{
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        *sent = http_send_error(req, HttpError::Internal, "internal");
        return false;
    }
    ccam::devices::CamCaps caps{};
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        caps = ctrl->camCaps();
    }
    if (http_cam_cap(caps, cap)) {
        return true;
    }
    return http_send_unsupported(req, capability_key, sent);
}

esp_err_t http_finish_ok(httpd_req_t *req, Caller caller, const char *data_json)
{
    if (caller == Caller::Operator) {
        http_slide_operator(req);
    }
    return http_send_ok(req, data_json);
}

MotionGate http_bus_admit(httpd_req_t *req, Caller caller)
{
    if (http_ota_busy()) {
        return MotionGate::OtaBusy;
    }
    return caller != Caller::None && http_caller(req) == caller
               ? MotionGate::Proceed : MotionGate::Denied;
}

bool http_bus_ok(httpd_req_t *req, MotionGate gate, esp_err_t *sent)
{
    switch (gate) {
    case MotionGate::Proceed:
        return true;
    case MotionGate::OtaBusy:
        *sent = http_send_error(req, HttpError::OtaBusy, "ota busy");
        break;
    default:
        *sent = http_send_error(req, HttpError::Unauthorized, "unauthorized");
        break;
    }
    return false;
}
