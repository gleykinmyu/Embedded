#include "http_setup.h"

#include "devices/integrated_ptz.hpp"
#include "eth_lan8720.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "http_body.h"
#include "http_device.h"
#include "http_gate.h"
#include "http_head_core.hpp"
#include "http_reply.h"
#include "http_setup_core.hpp"
#include "http_status.h"
#include "ota_busy.h"
#include "ph350_ctrl.h"

namespace {

bool setup_bus_ok(httpd_req_t *req, MotionGate gate, bool supported, const char *capability_key,
                  esp_err_t *sent)
{
    if (!http_bus_ok(req, gate, sent)) {
        return false;
    }
    return supported || http_send_unsupported(req, capability_key, sent);
}

esp_timer_handle_t reboot_timer()
{
    static esp_timer_handle_t timer = nullptr;
    if (timer == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { esp_restart(); };
        args.name = "net_reboot";
        if (esp_timer_create(&args, &timer) != ESP_OK) {
            return nullptr;
        }
    }
    return timer;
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
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), cap);
        if (gate == MotionGate::Proceed && supported) {
            auto &head = ctrl->pt();
            status = apply(head, static_cast<ccam::Switch>(enabled.enabled ? 1 : 0));
        }
    }
    if (!setup_bus_ok(req, gate, supported, capability_key, &sent)) {
        return sent;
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

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Status status = ccam::Status::Ok;
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = !cmd.has_camera_link || http_head_cap(ctrl->ptCaps(), Cap::PowerCameraLink);
        if (gate == MotionGate::Proceed && supported) {
            status = ctrl->pt().power(powerMode(cmd));
        }
    }
    if (!setup_bus_ok(req, gate, supported, "power_camera_link", &sent)) {
        return sent;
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

    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    ccam::Limitation new_state = ccam::Limitation::Release;
    ccam::Status status = ccam::Status::Ok;
    bool saved = false;
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), Cap::LimitToggle);
        if (gate == MotionGate::Proceed && supported) {
            auto &head = ctrl->pt();
            status = head.toggleLimitation(axis, &new_state);
            if (status == ccam::Status::Ok) {
                saved = ctrl->noteLimit(axis, new_state);
            }
        }
    }
    if (!setup_bus_ok(req, gate, supported, "limit_toggle", &sent)) {
        return sent;
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    if (!saved) {
        return http_send_error(req, HttpError::Internal, "limit changed; settings storage failed");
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
    bool saved = false;
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), Cap::LimitSet);
        if (gate == MotionGate::Proceed && supported) {
            auto &head = ctrl->pt();
            auto *ipt = static_cast<ccam::devices::IntegratedPtzBase *>(&head);
            status = ipt->setLimitationControl(axis, action);
            if (status == ccam::Status::Ok) {
                saved = ctrl->noteLimit(axis, action);
            }
        }
    }
    if (!setup_bus_ok(req, gate, supported, "limit_set", &sent)) {
        return sent;
    }
    if (status != ccam::Status::Ok) {
        return http_send_device_failure(req, status, nullptr);
    }
    if (!saved) {
        return http_send_error(req, HttpError::Internal, "limit changed; settings storage failed");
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
    bool saved = false;
    ccam::Status stop_status = ccam::Status::Ok;
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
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
                saved = ctrl->setAxisInvert(next, true);
            }
        }
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    if (stop_status != ccam::Status::Ok) {
        return http_send_device_failure(req, stop_status, nullptr);
    }
    if (!saved) {
        return http_send_error(req, HttpError::Internal, "orientation changed; settings storage failed");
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
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), Cap::TiltSpan);
        if (gate == MotionGate::Proceed && supported) {
            status = ctrl->pt().setTiltRange(span.range);
        }
    }
    if (!setup_bus_ok(req, gate, supported, "tilt_span", &sent)) {
        return sent;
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
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), Cap::Wiper);
        if (gate == MotionGate::Proceed && supported) {
            status = ctrl->pt().setWiper(wiper.mode);
        }
    }
    if (!setup_bus_ok(req, gate, supported, "wiper", &sent)) {
        return sent;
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
    MotionGate gate;
    bool supported = false;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        supported = http_head_cap(ctrl->ptCaps(), Cap::Fan);
        if (gate == MotionGate::Proceed && supported) {
            auto &head = ctrl->pt();
            status = secondary ? head.setFan2(fan.mode) : head.setFan(fan.mode);
        }
    }
    if (!setup_bus_ok(req, gate, supported, "fan", &sent)) {
        return sent;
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

    using Result = Ph350Ctrl::ModelChange::Result;
    Ph350Ctrl::ModelChange change{Result::Unsupported};
    char head_name[32] = {};
    char cam_name[32] = {};
    MotionGate gate;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        gate = http_bus_admit(req, caller);
        if (gate == MotionGate::Proceed) {
            change = ctrl->setModels(models.head, models.camera, true);
            if (change.result == Result::Applied) {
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
    }
    if (!http_bus_ok(req, gate, &sent)) {
        return sent;
    }
    switch (change.result) {
    case Result::Unsupported:
        return http_send_error(req, HttpError::InvalidParameter, "unsupported model");
    case Result::StopFailed:
        return http_send_device_failure(req, change.stop_status, nullptr);
    case Result::StorageFailed:
        return http_send_error(req, HttpError::Internal, "models applied in RAM; settings storage failed");
    case Result::Applied:
        break;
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
    if (!valid || !setup_api::isInterfaceAddress(cfg.address, cfg.mask) ||
        (cfg.has_gateway && !setup_api::isSubnetGateway(cfg.address, cfg.mask, cfg.gateway))) {
        return http_send_error(req, HttpError::InvalidParameter, "invalid IPv4 configuration");
    }

    HttpStatus *owner = http_owner(req);
    Ph350Ctrl *ctrl = http_ctrl(req);
    if (!owner || !ctrl) {
        return http_send_error(req, HttpError::Internal, "internal");
    }

    bool authorized = false;
    bool maintenance = false;
    ccam::Status stop = ccam::Status::Ok;
    {
        Ph350Ctrl::DeviceLock dev(*ctrl);
        authorized = http_caller(req) == caller;
        if (authorized) {
            maintenance = maintenanceBegin();
        }
        if (maintenance) {
            stop = ctrl->haltMotion();
            if (stop != ccam::Status::Ok) {
                maintenanceEnd();
            }
        }
    }
    if (!authorized) {
        return http_send_error(req, HttpError::Unauthorized, "unauthorized");
    }
    if (!maintenance) {
        return http_send_error(req, HttpError::OtaBusy, "maintenance busy");
    }
    if (stop != ccam::Status::Ok) {
        return http_send_device_failure(req, stop, nullptr);
    }

    const esp_timer_handle_t timer = reboot_timer();
    if (timer == nullptr) {
        maintenanceEnd();
        return http_send_error(req, HttpError::Internal, "reboot timer creation failed");
    }

    uint32_t saved_gateway = 0;
    using Result = EthLan8720::ConfigureResult;
    const Result result = owner->eth().configure(cfg.address, cfg.mask, cfg.gateway, saved_gateway);
    if (result != Result::Applied) {
        maintenanceEnd();
        switch (result) {
        case Result::Invalid:
            return http_send_error(req, HttpError::InvalidParameter, "invalid IPv4 configuration");
        case Result::StorageFailed:
            return http_send_error(req, HttpError::Internal, "network settings storage failed");
        case Result::Busy:
            return http_send_error(req, HttpError::DeviceIo, "network settings busy");
        case Result::Applied:
            break;
        }
    }

    char data[128];
    if (setup_api::renderNetworkApplied(cfg.address, cfg.mask, saved_gateway, data, sizeof(data)) == 0) {
        maintenanceEnd();
        return http_send_error(req, HttpError::Buffer, "response buffer");
    }
    if (esp_timer_start_once(timer, 800000) != ESP_OK) {
        maintenanceEnd();
        return http_send_error(req, HttpError::Internal, "network settings saved; reboot scheduling failed");
    }

    return http_finish_ok(req, caller, data);
}
