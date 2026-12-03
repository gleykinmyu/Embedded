#include "http_motion_core.hpp"

#include "http_json.h"

#include <cstdio>
#include <cstring>

namespace motion_api {

const char *deliveryName(Delivery delivery)
{
    return delivery == Delivery::Acknowledged ? "acknowledged" : "transmitted";
}

bool parseMotionCommand(const cJSON *root, MotionCommand *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"pan", "tilt", "zoom", "focus", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    MotionCommand cmd;
    bool any = false;
    for (size_t i = 0; i < kAxisCount; ++i) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, kAxisNames[i]);
        if (item == nullptr) {
            continue;
        }
        int value = 0;
        if (!http_json_int(item, &value) || value < -100 || value > 100) {
            return false;
        }
        cmd.present[i] = true;
        cmd.speed[i] = static_cast<int8_t>(value);
        any = true;
    }
    if (!any) {
        return false;
    }
    *out = cmd;
    return true;
}

bool parseRate(const cJSON *root, uint8_t *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"rate", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    int value = 0;
    if (!http_json_int(cJSON_GetObjectItemCaseSensitive(root, "rate"), &value) || value < 1 ||
        value > 100) {
        return false;
    }
    *out = static_cast<uint8_t>(value);
    return true;
}

GateVerdict verdictOfGate(MotionGate gate, ccam::Status detail)
{
    GateVerdict verdict;
    switch (gate) {
    case MotionGate::Proceed:
        break;
    case MotionGate::OtaBusy:
        verdict.kind = Refusal::OtaBusy;
        break;
    case MotionGate::Denied:
        verdict.kind = Refusal::Unauthorized;
        break;
    case MotionGate::StopFailed:
        verdict.kind = Refusal::Device;
        verdict.status = detail != ccam::Status::Ok ? detail : ccam::Status::Io;
        break;
    case MotionGate::HaltOpen:
    case MotionGate::Superseded:
    default:
        verdict.kind = Refusal::Device;
        verdict.status = ccam::Status::Io;
        break;
    }
    return verdict;
}

HomeResult homeSequence(MotionAxes &motion, ccam::devices::PtDeviceBase &head, MotionAxes::ClockUs now)
{
    HomeResult result;
    result.status = motion.haltTracked(head, now);
    if (result.status == ccam::Status::Ok) {
        result.status = head.goHome();
    }
    if (result.status == ccam::Status::Ok) {
        uint8_t preset = 0;
        if (head.requestLatestPreset(preset) == ccam::Status::Ok && preset >= 1) {
            result.latest = preset;
        }
    }
    return result;
}

const char *axisStateName(AxisState state)
{
    switch (state) {
    case AxisState::Moving:
        return "moving";
    case AxisState::StopPending:
        return "stop_pending";
    case AxisState::Idle:
    default:
        return "idle";
    }
}

AxisState axisStateOf(MotionAxes::Mode mode)
{
    switch (mode) {
    case MotionAxes::Mode::Hold:
    case MotionAxes::Mode::Lease:
        return AxisState::Moving;
    case MotionAxes::Mode::StopPending:
        return AxisState::StopPending;
    case MotionAxes::Mode::Idle:
    default:
        return AxisState::Idle;
    }
}

MotionView snapshotOf(const MotionAxes &motion)
{
    MotionView view;
    for (size_t i = 0; i < kAxisCount; ++i) {
        view.axes[i] = axisStateOf(motion.slot(kAxes[i]).mode);
    }
    view.stop_failed = motion.globalStopOpen();
    return view;
}

namespace {

/** Дописывает готовый текст. false — не поместилось. */
bool add(char *out, size_t cap, size_t *len, const char *text)
{
    const size_t n = std::strlen(text);
    if (*len + n >= cap) {
        return false;
    }
    std::memcpy(out + *len, text, n + 1);
    *len += n;
    return true;
}

bool add_int(char *out, size_t cap, size_t *len, long value)
{
    char tmp[24];
    const int n = snprintf(tmp, sizeof(tmp), "%ld", value);
    return n > 0 && add(out, cap, len, tmp);
}

} // namespace

size_t renderMotionAccepted(const MotionCommand &cmd, char *out, size_t cap)
{
    if (out == nullptr || cap == 0) {
        return 0;
    }
    size_t len = 0;
    out[0] = '\0';
    bool ok = add(out, cap, &len, "{\"axes\":{");
    bool first = true;
    for (size_t i = 0; ok && i < kAxisCount; ++i) {
        if (!cmd.present[i]) {
            continue;
        }
        ok = add(out, cap, &len, first ? "\"" : ",\"") && add(out, cap, &len, kAxisNames[i]) &&
             add(out, cap, &len, "\":") && add_int(out, cap, &len, cmd.speed[i]);
        first = false;
    }
    ok = ok && add(out, cap, &len, "},\"lease_ms\":") && add_int(out, cap, &len, kLeaseMs) &&
         add(out, cap, &len, ",\"delivery\":\"") && add(out, cap, &len, deliveryName(Delivery::Transmitted)) &&
         add(out, cap, &len, "\"}");
    return ok ? len : 0;
}

size_t renderStopAccepted(char *out, size_t cap)
{
    if (out == nullptr) {
        return 0;
    }
    const int n = snprintf(out, cap, "{\"axes\":[\"pan\",\"tilt\",\"zoom\",\"focus\"],\"delivery\":\"%s\"}",
                           deliveryName(Delivery::Transmitted));
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderAck(Delivery delivery, char *out, size_t cap)
{
    if (out == nullptr) {
        return 0;
    }
    const int n = snprintf(out, cap, "{\"delivery\":\"%s\"}", deliveryName(delivery));
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderRate(uint8_t rate, char *out, size_t cap)
{
    if (out == nullptr) {
        return 0;
    }
    const int n = snprintf(out, cap, "{\"rate\":%u}", static_cast<unsigned>(rate));
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderMotionDetails(const MotionOutcome &outcome, char *out, size_t cap)
{
    if (out == nullptr || cap == 0) {
        return 0;
    }
    size_t len = 0;
    out[0] = '\0';
    bool ok = add(out, cap, &len, "{\"applied_axes\":[");
    bool first = true;
    for (size_t i = 0; ok && i < kAxisCount; ++i) {
        if ((outcome.applied & (1u << i)) == 0) {
            continue;
        }
        ok = add(out, cap, &len, first ? "\"" : ",\"") && add(out, cap, &len, kAxisNames[i]) &&
             add(out, cap, &len, "\"");
        first = false;
    }
    ok = ok && add(out, cap, &len, "]");
    if (ok && outcome.failed >= 0 && static_cast<size_t>(outcome.failed) < kAxisCount) {
        ok = add(out, cap, &len, ",\"failed_axis\":\"") && add(out, cap, &len, kAxisNames[outcome.failed]) &&
             add(out, cap, &len, "\"");
    }
    ok = ok && add(out, cap, &len, "}");
    return ok ? len : 0;
}
} // namespace motion_api
