#include "http_setup_core.hpp"

#include "http_json.h"

#include <cstdio>
#include <cstring>

namespace setup_api {

namespace {

static const char *const kHeadModels[] = {
    "ph350", "ph360", "ph650", "ph405", "he130", "he870", "ue150", nullptr,
};
static const char *const kCamModels[] = {"e650", "e600", "he130", "he870", "ue150", nullptr};

bool token_known(const char *key, const char *const *table)
{
    if (key == nullptr) {
        return false;
    }
    for (const char *const *row = table; *row; ++row) {
        if (std::strcmp(key, *row) == 0) {
            return true;
        }
    }
    return false;
}

bool parse_octet(const char *begin, const char *end, uint8_t *out)
{
    if (begin >= end) {
        return false;
    }
    if (end - begin > 3) {
        return false;
    }
    if (begin + 1 < end && begin[0] == '0') {
        return false;
    }
    unsigned value = 0;
    for (const char *p = begin; p < end; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10u + static_cast<unsigned>(*p - '0');
        if (value > 255u) {
            return false;
        }
    }
    *out = static_cast<uint8_t>(value);
    return true;
}

uint32_t pack_ipv4(uint8_t o0, uint8_t o1, uint8_t o2, uint8_t o3)
{
    return static_cast<uint32_t>(o0) | (static_cast<uint32_t>(o1) << 8) |
           (static_cast<uint32_t>(o2) << 16) | (static_cast<uint32_t>(o3) << 24);
}

} // namespace

bool parseLimitAxisPath(const char *name, ccam::LimitAxis *out)
{
    if (name == nullptr || out == nullptr) {
        return false;
    }
    using ccam::LimitAxis;
    if (std::strcmp(name, "tilt_up") == 0) {
        *out = LimitAxis::TiltUp;
        return true;
    }
    if (std::strcmp(name, "tilt_down") == 0) {
        *out = LimitAxis::TiltDown;
        return true;
    }
    if (std::strcmp(name, "pan_left") == 0) {
        *out = LimitAxis::PanLeft;
        return true;
    }
    if (std::strcmp(name, "pan_right") == 0) {
        *out = LimitAxis::PanRight;
        return true;
    }
    return false;
}

bool parseLimitWrite(const cJSON *root, LimitWriteBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"state", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *state = http_require(root, "state", cJSON_String);
    if (state == nullptr || state->valuestring == nullptr) {
        return false;
    }
    if (std::strcmp(state->valuestring, "clear") == 0) {
        out->state = LimitApiState::Clear;
        return true;
    }
    if (std::strcmp(state->valuestring, "set") == 0) {
        out->state = LimitApiState::Set;
        return true;
    }
    return false;
}

bool parsePowerCommand(const cJSON *root, PowerBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(root, "state");
    if (state == nullptr || state->type != cJSON_String || state->valuestring == nullptr) {
        return false;
    }
    PowerBody body;
    if (std::strcmp(state->valuestring, "off") == 0) {
        body.off = true;
        static const char *const kKeys[] = {"state", nullptr};
        if (http_reject_unknown(root, kKeys)) {
            return false;
        }
        *out = body;
        return true;
    }
    if (std::strcmp(state->valuestring, "on") != 0) {
        return false;
    }
    static const char *const kKeys[] = {"state", "camera_link", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *link = cJSON_GetObjectItemCaseSensitive(root, "camera_link");
    if (link != nullptr) {
        if (link->type != cJSON_String || link->valuestring == nullptr) {
            return false;
        }
        body.has_camera_link = true;
        if (std::strcmp(link->valuestring, "enable") == 0) {
            body.camera_link_enable = true;
        } else if (std::strcmp(link->valuestring, "disable") == 0) {
            body.camera_link_enable = false;
        } else {
            return false;
        }
    }
    *out = body;
    return true;
}

bool parseAxisOrientationPatch(const cJSON *root, AxisOrientationPatch *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"pan", "tilt", "zoom", "focus", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    AxisOrientationPatch patch;
    bool any = false;
    for (const char *const *key = kKeys; *key; ++key) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, *key);
        if (item == nullptr) {
            continue;
        }
        if (item->type == cJSON_NULL || (item->type != cJSON_True && item->type != cJSON_False)) {
            return false;
        }
        const bool value = cJSON_IsTrue(item);
        any = true;
        if (std::strcmp(*key, "pan") == 0) {
            patch.has_pan = true;
            patch.pan = value;
        } else if (std::strcmp(*key, "tilt") == 0) {
            patch.has_tilt = true;
            patch.tilt = value;
        } else if (std::strcmp(*key, "zoom") == 0) {
            patch.has_zoom = true;
            patch.zoom = value;
        } else if (std::strcmp(*key, "focus") == 0) {
            patch.has_focus = true;
            patch.focus = value;
        }
    }
    if (!any) {
        return false;
    }
    *out = patch;
    return true;
}

bool parseTiltSpan(const cJSON *root, TiltSpanBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"span", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *span = http_require(root, "span", cJSON_String);
    if (span == nullptr || span->valuestring == nullptr) {
        return false;
    }
    if (std::strcmp(span->valuestring, "narrow") == 0) {
        out->range = ccam::TiltRange::Narrow;
        return true;
    }
    if (std::strcmp(span->valuestring, "wide") == 0) {
        out->range = ccam::TiltRange::Wide;
        return true;
    }
    return false;
}

bool parseFanMode(const cJSON *root, FanBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"mode", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *mode = http_require(root, "mode", cJSON_String);
    if (mode == nullptr || mode->valuestring == nullptr) {
        return false;
    }
    const char *s = mode->valuestring;
    if (std::strcmp(s, "auto") == 0) {
        out->mode = ccam::FanMode::Auto;
        return true;
    }
    if (std::strcmp(s, "high") == 0) {
        out->mode = ccam::FanMode::High;
        return true;
    }
    if (std::strcmp(s, "mid") == 0) {
        out->mode = ccam::FanMode::Mid;
        return true;
    }
    if (std::strcmp(s, "low") == 0) {
        out->mode = ccam::FanMode::Low;
        return true;
    }
    return false;
}

bool parseWiperMode(const cJSON *root, WiperBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"mode", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *mode = http_require(root, "mode", cJSON_String);
    if (mode == nullptr || mode->valuestring == nullptr) {
        return false;
    }
    const char *s = mode->valuestring;
    if (std::strcmp(s, "off") == 0) {
        out->mode = ccam::WiperMode::Off;
        return true;
    }
    if (std::strcmp(s, "fast") == 0) {
        out->mode = ccam::WiperMode::Fast;
        return true;
    }
    if (std::strcmp(s, "slow") == 0) {
        out->mode = ccam::WiperMode::Slow;
        return true;
    }
    return false;
}

bool headModelFromApi(const char *key, ccam::devices::PtModelId *out)
{
    if (!token_known(key, kHeadModels) || out == nullptr) {
        return false;
    }
    const auto id = ccam::devices::ptModelFromKey(key);
    if (std::strcmp(ccam::devices::ptModelKey(id), key) != 0) {
        return false;
    }
    *out = id;
    return true;
}

bool cameraModelFromApi(const char *key, ccam::devices::CameraModelId *out)
{
    if (!token_known(key, kCamModels) || out == nullptr) {
        return false;
    }
    const auto id = ccam::devices::camModelFromKey(key);
    if (std::strcmp(ccam::devices::camModelKey(id), key) != 0) {
        return false;
    }
    *out = id;
    return true;
}

bool parseBridgeModels(const cJSON *root, BridgeModelsBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"head", "camera", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *head = http_require(root, "head", cJSON_String);
    const cJSON *camera = http_require(root, "camera", cJSON_String);
    if (head == nullptr || camera == nullptr || head->valuestring == nullptr ||
        camera->valuestring == nullptr) {
        return false;
    }
    BridgeModelsBody body;
    if (!headModelFromApi(head->valuestring, &body.head) ||
        !cameraModelFromApi(camera->valuestring, &body.camera)) {
        return false;
    }
    *out = body;
    return true;
}

bool parseIpv4Decimal(const char *s, uint32_t *out)
{
    if (s == nullptr || out == nullptr || s[0] == '\0') {
        return false;
    }
    if (s[0] == ' ' || s[0] == '\t') {
        return false;
    }
    const size_t n = std::strlen(s);
    if (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
        return false;
    }
    uint8_t octets[4];
    size_t part = 0;
    const char *begin = s;
    for (const char *p = s;; ++p) {
        if (*p == '.' || *p == '\0') {
            if (part >= 4 || !parse_octet(begin, p, &octets[part])) {
                return false;
            }
            ++part;
            if (*p == '\0') {
                break;
            }
            begin = p + 1;
        }
    }
    if (part != 4) {
        return false;
    }
    *out = pack_ipv4(octets[0], octets[1], octets[2], octets[3]);
    return true;
}

bool isContiguousSubnetMask(uint32_t mask)
{
    const uint32_t prefix = ((mask & 0x000000FFu) << 24) | ((mask & 0x0000FF00u) << 8) |
                            ((mask & 0x00FF0000u) >> 8) | ((mask & 0xFF000000u) >> 24);
    return prefix != 0 && (prefix | (prefix - 1u)) == 0xFFFFFFFFu;
}

bool isInterfaceAddress(uint32_t ip, uint32_t mask)
{
    if (ip == 0 || ip == 0xFFFFFFFFu || !isContiguousSubnetMask(mask)) {
        return false;
    }
    const uint32_t host = ip & ~mask;
    // /31 has no ordinary host addresses. A /32 may be used without a gateway.
    return mask == 0xFFFFFFFFu || (host != 0 && host != ~mask);
}

bool isSubnetGateway(uint32_t ip, uint32_t mask, uint32_t gateway)
{
    return gateway == 0 ||
           (isInterfaceAddress(gateway, mask) && gateway != ip &&
            (ip & mask) == (gateway & mask));
}

bool parseNetworkConfig(const cJSON *root, NetworkBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"address", "mask", "gateway", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *address = http_require(root, "address", cJSON_String);
    const cJSON *mask = http_require(root, "mask", cJSON_String);
    if (address == nullptr || mask == nullptr || address->valuestring == nullptr ||
        mask->valuestring == nullptr) {
        return false;
    }
    NetworkBody body;
    if (!parseIpv4Decimal(address->valuestring, &body.address) ||
        !parseIpv4Decimal(mask->valuestring, &body.mask) ||
        !isContiguousSubnetMask(body.mask)) {
        return false;
    }
    const cJSON *gateway = cJSON_GetObjectItemCaseSensitive(root, "gateway");
    if (gateway != nullptr) {
        if (gateway->type != cJSON_String || gateway->valuestring == nullptr) {
            return false;
        }
        if (!parseIpv4Decimal(gateway->valuestring, &body.gateway)) {
            return false;
        }
        body.has_gateway = true;
    }
    *out = body;
    return true;
}

void formatIpv4(uint32_t address, char *out, size_t cap)
{
    if (!out || cap < 8) {
        return;
    }
    const uint8_t o0 = static_cast<uint8_t>(address & 0xFFu);
    const uint8_t o1 = static_cast<uint8_t>((address >> 8) & 0xFFu);
    const uint8_t o2 = static_cast<uint8_t>((address >> 16) & 0xFFu);
    const uint8_t o3 = static_cast<uint8_t>((address >> 24) & 0xFFu);
    std::snprintf(out, cap, "%u.%u.%u.%u", o0, o1, o2, o3);
}

const char *limitPathName(ccam::LimitAxis axis)
{
    using ccam::LimitAxis;
    switch (axis) {
    case LimitAxis::TiltUp:
        return "tilt_up";
    case LimitAxis::TiltDown:
        return "tilt_down";
    case LimitAxis::PanLeft:
        return "pan_left";
    case LimitAxis::PanRight:
        return "pan_right";
    }
    return "tilt_up";
}

const char *limitStateName(LimitApiState state)
{
    return state == LimitApiState::Set ? "set" : "clear";
}

const char *limitIndicatorName(uint8_t raw)
{
    switch (raw) {
    case 1:
        return "clear";
    case 2:
        return "set";
    default:
        return "unknown";
    }
}

const char *headModelApiKey(ccam::devices::PtModelId id)
{
    const char *key = ccam::devices::ptModelKey(id);
    return token_known(key, kHeadModels) ? key : nullptr;
}

const char *cameraModelApiKey(ccam::devices::CameraModelId id)
{
    const char *key = ccam::devices::camModelKey(id);
    return token_known(key, kCamModels) ? key : nullptr;
}

size_t renderLimitResult(ccam::LimitAxis axis, LimitApiState state, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"axis\":\"%s\",\"state\":\"%s\"}", limitPathName(axis),
                                limitStateName(state));
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderAxisOrientation(bool pan, bool tilt, bool zoom, bool focus, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"pan\":%s,\"tilt\":%s,\"zoom\":%s,\"focus\":%s}",
                                pan ? "true" : "false", tilt ? "true" : "false",
                                zoom ? "true" : "false", focus ? "true" : "false");
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderTiltSpan(ccam::TiltRange range, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const char *span = range == ccam::TiltRange::Wide ? "wide" : "narrow";
    const int n = std::snprintf(out, cap, "{\"span\":\"%s\"}", span);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPowerAccepted(const PowerBody &cmd, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    if (cmd.off) {
        const int n = std::snprintf(out, cap, "{\"state\":\"off\"}");
        return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
    }
    if (!cmd.has_camera_link) {
        const int n = std::snprintf(out, cap, "{\"state\":\"on\"}");
        return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
    }
    const char *link = cmd.camera_link_enable ? "enable" : "disable";
    const int n = std::snprintf(out, cap, "{\"state\":\"on\",\"camera_link\":\"%s\"}", link);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderBridgeModelsApplied(const BridgeModelsBody &models, const char *head_name,
                                 const char *cam_name, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const char *head_key = headModelApiKey(models.head);
    const char *camera_key = cameraModelApiKey(models.camera);
    if (head_key == nullptr || camera_key == nullptr) {
        return 0;
    }
    const char *hn = head_name ? head_name : "";
    const char *cn = cam_name ? cam_name : "";
    const int n = std::snprintf(out, cap,
                                "{\"head\":\"%s\",\"camera\":\"%s\",\"head_name\":\"%s\","
                                "\"camera_name\":\"%s\"}",
                                head_key, camera_key, hn, cn);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderNetworkApplied(uint32_t address, uint32_t mask, uint32_t gateway, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    char ip[16];
    char mk[16];
    char gw[16];
    formatIpv4(address, ip, sizeof(ip));
    formatIpv4(mask, mk, sizeof(mk));
    formatIpv4(gateway, gw, sizeof(gw));
    const int n = std::snprintf(out, cap,
                                "{\"address\":\"%s\",\"mask\":\"%s\",\"gateway\":\"%s\","
                                "\"reboot\":true}",
                                ip, mk, gw);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

} // namespace setup_api