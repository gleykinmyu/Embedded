#include "http_setup.h"

#include "devices/integrated_ptz.hpp"
#include "eth_lan8720.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_body.h"
#include "http_device.h"
#include "http_gate.h"
#include "http_head_core.hpp"
#include "http_reply.h"
#include "http_setup_core.hpp"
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

void schedule_reboot()
{
    static esp_timer_handle_t timer = nullptr;
    if (timer == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { esp_restart(); };
        args.name = "net_reboot";
        if (esp_timer_create(&args, &timer) != ESP_OK) {
            timer = nullptr;
        }
    }
    if (timer != nullptr && !esp_timer_is_active(timer)) {
        if (esp_timer_start_once(timer, 800000) == ESP_OK) {
            return;
        }
    }
    (void)xTaskCreate(
        [](void *) {
            vTaskDelay(pdMS_TO_TICKS(800));
            esp_restart();
        },
        "net_reboot", 3072, nullptr, 5, nullptr);
}

ccam::Limitation limitFromApi(setup_api::LimitApiState state)
{
    return state == setup_api::LimitApiState::Set ? ccam::Limitation::Set : ccam::Limitation::Release;
}

setup_api::LimitApiState limitToApi(ccam::Limitation state)
{
    return state == ccam::Limitation::Set ? setup_api::LimitApiState::Set : setup_api::LimitApiState::Clear;
}

pt::PowerMode powerMode(const setup_api::PowerBody &cmd)
{
    if (cmd.off) {
        return pt::PowerMode::Off;
    }
    if (!cmd.has_camera_link) {
        return pt::PowerMode::On;
    }
    return cmd.camera_link_enable ? pt::PowerMode::OnWithCameraTx : pt::PowerMode::OnWithoutCameraTx;
}

using EnabledFn = ccam::Status (*)(ccam::devices::PtDeviceBase &, ccam::Switch mode);

esp_err_t put_enabled_bus(httpd_req_t *req, Cap cap, const char *capability_key, EnabledFn apply)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, cap, capability_key, &sent)) {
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

    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        auto &head = ctrl->pt();
        status = apply(head, static_cast<ccam::Switch>(enabled.enabled ? 1 : 0));
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[32];
    if (head_api::renderEnabled(enabled.enabled, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

} // namespace

esp_err_t http_post_power(httpd_req_t *req)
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
    setup_api::PowerBody cmd;
    const bool valid = setup_api::parsePowerCommand(body.root, &cmd);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }
    if (cmd.has_camera_link) {
        if (!http_require_head_cap(req, Cap::PowerCameraLink, "power_camera_link", &sent)) {
            return sent;
        }
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        status = ctrl->pt().power(powerMode(cmd));
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[64];
    if (setup_api::renderPowerAccepted(cmd, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_post_limit_toggle(httpd_req_t *req, ccam::LimitAxis axis)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::LimitToggle, "limit_toggle", &sent)) {
        return sent;
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Limitation new_state = ccam::Limitation::Release;
    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        auto &head = ctrl->pt();
        status = head.toggleLimitation(axis, &new_state);
        if (status == ccam::Status::Ok) {
            ctrl->noteLimit(axis, new_state);
        }
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[64];
    if (setup_api::renderLimitResult(axis, limitToApi(new_state), data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_limit(httpd_req_t *req, ccam::LimitAxis axis)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::LimitSet, "limit_set", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    setup_api::LimitWriteBody write;
    const bool valid = setup_api::parseLimitWrite(body.root, &write);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    const ccam::Limitation action = limitFromApi(write.state);
    ccam::Status status = ccam::Status::Param;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        auto &head = ctrl->pt();
        auto *ipt = static_cast<ccam::devices::IntegratedPtzBase *>(&head);
        status = ipt->setLimitationControl(axis, action);
        if (status == ccam::Status::Ok) {
            ctrl->noteLimit(axis, action);
        }
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[64];
    if (setup_api::renderLimitResult(axis, write.state, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_patch_installation_axes(httpd_req_t *req)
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
    setup_api::AxisOrientationPatch patch;
    const bool valid = setup_api::parseAxisOrientationPatch(body.root, &patch);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    pt::AxisInvert next{};
    ccam::Status stop_status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        next = ctrl->axisInvert();
        if (patch.has_pan) {
            next.pan = patch.pan;
        }
        if (patch.has_tilt) {
            next.tilt = patch.tilt;
        }
        if (patch.has_zoom) {
            next.zoom = patch.zoom;
        }
        if (patch.has_focus) {
            next.focus = patch.focus;
        }
        const pt::AxisInvert prev = ctrl->axisInvert();
        const auto stop_if_invert_changed = [&](bool changed, pt::Axis axis) {
            if (!changed || stop_status != ccam::Status::Ok) {
                return;
            }
            const ccam::Status st = ctrl->stopAxis(axis);
            if (st != ccam::Status::Ok) {
                stop_status = st;
            }
        };
        stop_if_invert_changed(prev.pan != next.pan, pt::Axis::Pan);
        stop_if_invert_changed(prev.tilt != next.tilt, pt::Axis::Tilt);
        stop_if_invert_changed(prev.zoom != next.zoom, pt::Axis::Zoom);
        stop_if_invert_changed(prev.focus != next.focus, pt::Axis::Focus);
        if (stop_status == ccam::Status::Ok) {
            ctrl->setAxisInvert(next, true);
        }
    }
    if (stop_status != ccam::Status::Ok) {
        return http_send_device_failure(req, stop_status, nullptr);
    }
    char data[96];
    if (setup_api::renderAxisOrientation(next.pan, next.tilt, next.zoom, next.focus, data,
                                         sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_installation_tilt_span(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::TiltSpan, "tilt_span", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    setup_api::TiltSpanBody span;
    const bool valid = setup_api::parseTiltSpan(body.root, &span);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        status = ctrl->pt().setTiltRange(span.range);
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[32];
    if (setup_api::renderTiltSpan(span.range, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_tally(httpd_req_t *req)
{
    return put_enabled_bus(req, Cap::Tally, "tally",
                           [](ccam::devices::PtDeviceBase &head, ccam::Switch mode) {
                               return head.setTallyEnable(mode);
                           });
}

esp_err_t http_put_wireless_control(httpd_req_t *req)
{
    return put_enabled_bus(req, Cap::Wireless, "wireless",
                           [](ccam::devices::PtDeviceBase &head, ccam::Switch mode) {
                               return head.setWirelessControl(mode);
                           });
}

esp_err_t http_put_washer(httpd_req_t *req)
{
    return put_enabled_bus(req, Cap::Washer, "washer",
                           [](ccam::devices::PtDeviceBase &head, ccam::Switch mode) {
                               return head.setWasher(mode);
                           });
}

esp_err_t http_put_option_output(httpd_req_t *req)
{
    return put_enabled_bus(req, Cap::Option, "option",
                           [](ccam::devices::PtDeviceBase &head, ccam::Switch mode) {
                               return head.setOption(mode);
                           });
}

esp_err_t http_put_wiper(httpd_req_t *req)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Wiper, "wiper", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    setup_api::WiperBody wiper;
    const bool valid = setup_api::parseWiperMode(body.root, &wiper);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        status = ctrl->pt().setWiper(wiper.mode);
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    const char *mode =
        wiper.mode == ccam::WiperMode::Fast ? "fast"
                                              : (wiper.mode == ccam::WiperMode::Slow ? "slow" : "off");
    char data[48];
    const int n = snprintf(data, sizeof(data), "{\"mode\":\"%s\"}", mode);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(data)) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_fan(httpd_req_t *req, bool secondary)
{
    esp_err_t sent = ESP_OK;
    Caller caller = Caller::None;
    if (!http_require_caller(req, &caller, &sent)) {
        return sent;
    }
    if (!bus_allowed(req, &sent)) {
        return sent;
    }
    if (!http_require_head_cap(req, Cap::Fan, "fan", &sent)) {
        return sent;
    }

    HttpBody body;
    if (!http_require_body(req, &body, &sent)) {
        return sent;
    }
    setup_api::FanBody fan;
    const bool valid = setup_api::parseFanMode(body.root, &fan);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    const char *mode = nullptr;
    switch (fan.mode) {
    case ccam::FanMode::Auto:
        mode = "auto";
        break;
    case ccam::FanMode::High:
        mode = "high";
        break;
    case ccam::FanMode::Mid:
        mode = "mid";
        break;
    case ccam::FanMode::Low:
        mode = "low";
        break;
    default:
        mode = "auto";
        break;
    }

    ccam::Status status = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        auto &head = ctrl->pt();
        status = secondary ? head.setFan2(fan.mode) : head.setFan(fan.mode);
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    char data[64];
    const int n = snprintf(data, sizeof(data), "{\"fan\":\"%s\",\"mode\":\"%s\"}",
                           secondary ? "secondary" : "primary", mode);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(data)) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_bridge_models(httpd_req_t *req)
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
    setup_api::BridgeModelsBody models;
    const bool valid = setup_api::parseBridgeModels(body.root, &models);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    bool ok = false;
    char head_name[32] = {};
    char cam_name[32] = {};
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        ok = ctrl->setModels(models.head, models.camera, true);
        if (ok) {
            const char *hn = ctrl->pt().modelLabel();
            const char *cn = ctrl->cam().modelLabel();
            if (hn) {
                snprintf(head_name, sizeof(head_name), "%s", hn);
            }
            if (cn) {
                snprintf(cam_name, sizeof(cam_name), "%s", cn);
            }
        }
    }
    if (!ok) {
        return http_send_device_failure(req, ccam::Status::Param, nullptr);
    }
    char data[192];
    if (setup_api::renderBridgeModelsApplied(models, head_name, cam_name, data, sizeof(data)) == 0) {
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}

esp_err_t http_put_network(httpd_req_t *req)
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
    setup_api::NetworkBody cfg;
    const bool valid = setup_api::parseNetworkConfig(body.root, &cfg);
    http_body_free(&body);
    if (!valid) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid parameter");
    }

    HttpStatus *owner = http_owner(req);
    if (!owner) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    EthLan8720 &eth = owner->eth();
    uint32_t prev_ip = 0;
    uint32_t prev_mask = 0;
    uint32_t prev_gw = 0;
    uint32_t prev_dns = 0;
    eth.readCfg(&prev_ip, &prev_mask, &prev_gw, &prev_dns);

    const uint32_t gw = cfg.has_gateway ? cfg.gateway : 0u;
    if (!eth.configure(cfg.address, cfg.mask, gw)) {
        return http_send_device_failure(req, ccam::Status::Io, nullptr);
    }

    uint32_t committed_ip = 0;
    uint32_t committed_mask = 0;
    uint32_t committed_gw = 0;
    uint32_t committed_dns = 0;
    eth.readCfg(&committed_ip, &committed_mask, &committed_gw, &committed_dns);

    schedule_reboot();

    char data[128];
    if (setup_api::renderNetworkApplied(committed_ip, committed_mask, committed_gw, data,
                                         sizeof(data)) == 0) {
        (void)eth.commitCfg(prev_ip, prev_mask, prev_gw, prev_dns);
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    return http_finish_ok(req, caller, data);
}