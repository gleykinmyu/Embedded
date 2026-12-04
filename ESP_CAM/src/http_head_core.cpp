#include "http_head_core.hpp"

#include "http_json.h"

#include <cstdio>
#include <cstring>

namespace head_api {

namespace {

bool query_value(const char *query, const char *key, char *out, size_t cap)
{
    if (!query || !key || !out || cap == 0) {
        return false;
    }
    const size_t key_len = std::strlen(key);
    const char *p = query;
    while (*p != '\0') {
        if (std::strncmp(p, key, key_len) == 0 && p[key_len] == '=') {
            p += key_len + 1;
            size_t o = 0;
            while (*p != '\0' && *p != '&' && o + 1 < cap) {
                out[o++] = *p++;
            }
            out[o] = '\0';
            return true;
        }
        while (*p != '\0' && *p != '&') {
            ++p;
        }
        if (*p == '&') {
            ++p;
        }
    }
    return false;
}

} // namespace

bool parsePresetPathSegment(const char *s, const char **rest, uint8_t *out_1_to_99)
{
    if (!s || !rest || !out_1_to_99 || s[0] < '1' || s[0] > '9') {
        return false;
    }
    int value = 0;
    const char *p = s;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        if (value > 99) {
            return false;
        }
        ++p;
    }
    if (value < 1) {
        return false;
    }
    if (*p != '\0' && *p != '/') {
        return false;
    }
    *out_1_to_99 = static_cast<uint8_t>(value);
    *rest = p;
    return true;
}

bool parseAimViewQuery(const char *query, AimViewKind *out, bool *invalid)
{
    if (out == nullptr || invalid == nullptr) {
        return false;
    }
    *invalid = false;
    *out = AimViewKind::Control;
    if (query == nullptr || query[0] == '\0') {
        return true;
    }
    char view[16] = {};
    if (!query_value(query, "view", view, sizeof(view))) {
        return true;
    }
    if (std::strcmp(view, "control") == 0) {
        *out = AimViewKind::Control;
        return true;
    }
    if (std::strcmp(view, "displayed") == 0) {
        *out = AimViewKind::Displayed;
        return true;
    }
    *invalid = true;
    return false;
}

bool parseDeviceUnit(const cJSON *item, uint16_t *out)
{
    int value = 0;
    if (item == nullptr || out == nullptr || !http_json_int(item, &value) || value < 0 ||
        value > static_cast<int>(kDeviceUnitMax)) {
        return false;
    }
    *out = static_cast<uint16_t>(value);
    return true;
}

bool parseAimTarget(const cJSON *root, AimTarget *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"pan", "tilt", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *pan = http_require(root, "pan", cJSON_Number);
    const cJSON *tilt = http_require(root, "tilt", cJSON_Number);
    if (!parseDeviceUnit(pan, &out->pan) || !parseDeviceUnit(tilt, &out->tilt)) {
        return false;
    }
    return true;
}

bool parseOpticsTarget(const cJSON *root, OpticsTarget *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"zoom", "focus", "iris", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    OpticsTarget target;
    bool any = false;
    const cJSON *zoom = cJSON_GetObjectItemCaseSensitive(root, "zoom");
    const cJSON *focus = cJSON_GetObjectItemCaseSensitive(root, "focus");
    const cJSON *iris = cJSON_GetObjectItemCaseSensitive(root, "iris");
    if (zoom != nullptr) {
        if (zoom->type == cJSON_NULL || !parseDeviceUnit(zoom, &target.zoom_v)) {
            return false;
        }
        target.zoom = true;
        any = true;
    }
    if (focus != nullptr) {
        if (focus->type == cJSON_NULL || !parseDeviceUnit(focus, &target.focus_v)) {
            return false;
        }
        target.focus = true;
        any = true;
    }
    if (iris != nullptr) {
        if (iris->type == cJSON_NULL || !parseDeviceUnit(iris, &target.iris_v)) {
            return false;
        }
        target.iris = true;
        any = true;
    }
    if (!any) {
        return false;
    }
    *out = target;
    return true;
}

bool parseEnabled(const cJSON *root, EnabledBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"enabled", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *item = http_require(root, "enabled", cJSON_False);
    if (item == nullptr) {
        item = http_require(root, "enabled", cJSON_True);
    }
    if (item == nullptr) {
        return false;
    }
    out->enabled = cJSON_IsTrue(item);
    return true;
}

bool parsePresetPath(const cJSON *root, PresetPathBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"path", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *path = http_require(root, "path", cJSON_String);
    if (path == nullptr || path->valuestring == nullptr) {
        return false;
    }
    if (std::strcmp(path->valuestring, "normal") == 0) {
        out->mode = ccam::PrMode::Normal;
        return true;
    }
    if (std::strcmp(path->valuestring, "diagonal") == 0) {
        out->mode = ccam::PrMode::Diagonal;
        return true;
    }
    return false;
}

bool parsePresetSpeed(const cJSON *root, PresetSpeedBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"speed", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *speed = http_require(root, "speed", cJSON_String);
    if (speed == nullptr || speed->valuestring == nullptr) {
        return false;
    }
    if (std::strcmp(speed->valuestring, "slow") == 0) {
        out->speed = ccam::PrSpeed::Slow;
        return true;
    }
    if (std::strcmp(speed->valuestring, "mid") == 0) {
        out->speed = ccam::PrSpeed::Mid;
        return true;
    }
    if (std::strcmp(speed->valuestring, "fast") == 0) {
        out->speed = ccam::PrSpeed::Fast;
        return true;
    }
    return false;
}

bool parsePresetSpeedTable(const cJSON *root, PresetSpeedTableBody *out)
{
    if (root == nullptr || out == nullptr || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"value", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    int value = 0;
    const cJSON *item = http_require(root, "value", cJSON_Number);
    if (!http_json_int(item, &value) || value < 0 || value > 4095) {
        return false;
    }
    out->value = static_cast<uint16_t>(value);
    return true;
}

size_t renderAimReading(AimViewKind view, uint16_t pan, uint16_t tilt, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const char *wire = view == AimViewKind::Control ? "control" : "displayed";
    const int n = std::snprintf(out, cap, "{\"view\":\"%s\",\"pan\":%u,\"tilt\":%u}", wire, pan, tilt);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderAimTarget(const AimTarget &target, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"pan\":%u,\"tilt\":%u}", target.pan, target.tilt);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderOpticsReading(const OpticsReading &reading, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"zoom\":%u,\"focus\":%u,\"iris\":%u}", reading.zoom,
                                reading.focus, reading.iris);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderOpticsTarget(const OpticsTarget &target, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    char *p = out;
    size_t left = cap;
    int n = std::snprintf(p, left, "{");
    if (n <= 0 || static_cast<size_t>(n) >= left) {
        return 0;
    }
    p += n;
    left -= static_cast<size_t>(n);
    bool first = true;
    if (target.zoom) {
        n = std::snprintf(p, left, "%s\"zoom\":%u", first ? "" : ",", target.zoom_v);
        if (n <= 0 || static_cast<size_t>(n) >= left) {
            return 0;
        }
        p += n;
        left -= static_cast<size_t>(n);
        first = false;
    }
    if (target.focus) {
        n = std::snprintf(p, left, "%s\"focus\":%u", first ? "" : ",", target.focus_v);
        if (n <= 0 || static_cast<size_t>(n) >= left) {
            return 0;
        }
        p += n;
        left -= static_cast<size_t>(n);
        first = false;
    }
    if (target.iris) {
        n = std::snprintf(p, left, "%s\"iris\":%u", first ? "" : ",", target.iris_v);
        if (n <= 0 || static_cast<size_t>(n) >= left) {
            return 0;
        }
        p += n;
        left -= static_cast<size_t>(n);
    }
    if (left < 2) {
        return 0;
    }
    std::snprintf(p, left, "}");
    return cap - left;
}

size_t renderEnabled(bool enabled, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"enabled\":%s}", enabled ? "true" : "false");
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPresetList(const bool occupied[100], char *out, size_t cap)
{
    if (!occupied || !out || cap == 0) {
        return 0;
    }
    char *p = out;
    size_t left = cap;
    int n = std::snprintf(p, left, "{\"occupied\":[");
    if (n <= 0 || static_cast<size_t>(n) >= left) {
        return 0;
    }
    p += n;
    left -= static_cast<size_t>(n);
    bool first = true;
    for (int i = 0; i < 100; ++i) {
        if (!occupied[i]) {
            continue;
        }
        n = std::snprintf(p, left, "%s%d", first ? "" : ",", i + 1);
        if (n <= 0 || static_cast<size_t>(n) >= left) {
            return 0;
        }
        p += n;
        left -= static_cast<size_t>(n);
        first = false;
    }
    if (left < 2) {
        return 0;
    }
    std::snprintf(p, left, "]}");
    return cap - left;
}

size_t renderLatestPreset(uint8_t number, bool active, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    if (number < 1) {
        const int n = std::snprintf(out, cap, "{\"number\":null,\"active\":%s}", active ? "true" : "false");
        return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
    }
    const int n = std::snprintf(out, cap, "{\"number\":%u,\"active\":%s}", number,
                                active ? "true" : "false");
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPresetNumber(uint8_t number, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"number\":%u}", number);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPresetPath(ccam::PrMode mode, char *out, size_t cap)
{
    const char *path = mode == ccam::PrMode::Diagonal ? "diagonal" : "normal";
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"path\":\"%s\"}", path);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPresetSpeed(ccam::PrSpeed speed, char *out, size_t cap)
{
    const char *name = "slow";
    if (speed == ccam::PrSpeed::Mid) {
        name = "mid";
    } else if (speed == ccam::PrSpeed::Fast) {
        name = "fast";
    }
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"speed\":\"%s\"}", name);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderPresetSpeedTable(uint16_t value, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"value\":%u}", value);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t renderOpticsPatchDetails(const OpticsPatchOutcome &outcome, char *out, size_t cap)
{
    static const char *kNames[] = {"zoom", "focus", "iris"};
    if (!out || cap == 0 || outcome.failed < 0 || outcome.failed > 2) {
        return 0;
    }
    char axes[48] = {};
    size_t o = 0;
    bool first = true;
    for (int i = 0; i < 3; ++i) {
        if ((outcome.applied & (1u << i)) == 0) {
            continue;
        }
        const int n = std::snprintf(axes + o, sizeof(axes) - o, "%s\"%s\"", first ? "" : ",", kNames[i]);
        if (n <= 0) {
            return 0;
        }
        o += static_cast<size_t>(n);
        first = false;
    }
    const int n = std::snprintf(out, cap, "{\"applied_axes\":[%s],\"failed_axis\":\"%s\"}", axes,
                                kNames[outcome.failed]);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

} // namespace head_api