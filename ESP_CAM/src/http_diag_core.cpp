#include "http_diag_core.hpp"

#include "http_json.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace diag_api {

namespace {

bool headCommandShape(const char *s)
{
    if (!s || s[0] == '\0') {
        return false;
    }
    if (!std::isalpha(static_cast<unsigned char>(s[0]))) {
        return false;
    }
    size_t n = 1;
    for (; s[n] != '\0'; ++n) {
        const unsigned char c = static_cast<unsigned char>(s[n]);
        if (n > 16 || !std::isalnum(c)) {
            return false;
        }
    }
    return true;
}

bool cameraCommandShape(const char *s)
{
    if (!s) {
        return false;
    }
    const size_t n = std::strlen(s);
    if (n < 3 || n > 8) {
        return false;
    }
    if (!std::isalpha(static_cast<unsigned char>(s[0]))) {
        return false;
    }
    for (size_t i = 1; i < n; ++i) {
        if (!std::isalnum(static_cast<unsigned char>(s[i]))) {
            return false;
        }
    }
    return true;
}

bool payloadShape(const char *s, size_t max_len)
{
    if (!s) {
        return true;
    }
    const size_t n = std::strlen(s);
    if (n > max_len) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!std::isalnum(static_cast<unsigned char>(s[i]))) {
            return false;
        }
    }
    return true;
}

bool eqNoCase(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    for (; *a && *b; ++a, ++b) {
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}

void appendPart(char *line, size_t cap, size_t *len, const char *part)
{
    if (!line || !len || !part) {
        return;
    }
    for (size_t i = 0; part[i] != '\0' && *len + 1 < cap; ++i) {
        line[*len] = part[i];
        ++(*len);
    }
    line[*len] = '\0';
}

/** Буквенное имя команды: начальная последовательность букв после # и пробелов. */
void letterCommandName(const char *frame, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (!frame) {
        return;
    }
    while (*frame != '\0' && std::isspace(static_cast<unsigned char>(*frame))) {
        ++frame;
    }
    if (*frame == '#') {
        ++frame;
        while (*frame != '\0' && std::isspace(static_cast<unsigned char>(*frame))) {
            ++frame;
        }
    }
    size_t n = 0;
    while (frame[n] != '\0' && std::isalpha(static_cast<unsigned char>(frame[n])) && n + 1 < cap) {
        out[n] = frame[n];
        ++n;
    }
    out[n] = '\0';
}

bool isBlockedLetterName(const char *name)
{
    if (!name || name[0] == '\0') {
        return false;
    }
    return eqNoCase(name, "P") || eqNoCase(name, "T") || eqNoCase(name, "Z") ||
           eqNoCase(name, "F") || eqNoCase(name, "I") || eqNoCase(name, "PTS") ||
           eqNoCase(name, "RO");
}

bool isBlockedVelocityLine(const char *frame_line)
{
    char name[17];
    letterCommandName(frame_line, name, sizeof(name));
    return isBlockedLetterName(name);
}

} // namespace

bool isBlockedVelocityHeadFrame(const char *command, const char *payload)
{
    char line[48];
    size_t len = 0;
    line[0] = '\0';
    appendPart(line, sizeof(line), &len, command);
    appendPart(line, sizeof(line), &len, payload);
    if (len == 0) {
        return false;
    }
    return isBlockedVelocityLine(line);
}

bool parseHeadFrame(const cJSON *root, HeadFrameBody *out)
{
    if (!root || !out || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"command", "payload", "await_reply", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "command");
    if (!cJSON_IsString(cmd) || cmd->valuestring == nullptr || !headCommandShape(cmd->valuestring)) {
        return false;
    }
    HeadFrameBody body{};
    std::snprintf(body.command, sizeof(body.command), "%s", cmd->valuestring);
    const cJSON *payload = cJSON_GetObjectItemCaseSensitive(root, "payload");
    if (payload != nullptr) {
        if (!cJSON_IsString(payload) || payload->valuestring == nullptr ||
            !payloadShape(payload->valuestring, sizeof(body.payload) - 1)) {
            return false;
        }
        body.has_payload = payload->valuestring[0] != '\0';
        std::snprintf(body.payload, sizeof(body.payload), "%s", payload->valuestring);
    }
    const cJSON *await_item = cJSON_GetObjectItemCaseSensitive(root, "await_reply");
    if (await_item != nullptr) {
        if (!cJSON_IsBool(await_item)) {
            return false;
        }
        body.await_reply = cJSON_IsTrue(await_item);
    }
    *out = body;
    return true;
}

bool parseCameraFrame(const cJSON *root, CameraFrameBody *out)
{
    if (!root || !out || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"command", "payload", "await_reply", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "command");
    if (!cJSON_IsString(cmd) || cmd->valuestring == nullptr || !cameraCommandShape(cmd->valuestring)) {
        return false;
    }
    CameraFrameBody body{};
    std::snprintf(body.command, sizeof(body.command), "%s", cmd->valuestring);
    const cJSON *payload = cJSON_GetObjectItemCaseSensitive(root, "payload");
    if (payload != nullptr) {
        if (!cJSON_IsString(payload) || payload->valuestring == nullptr ||
            !payloadShape(payload->valuestring, sizeof(body.payload) - 1)) {
            return false;
        }
        body.has_payload = payload->valuestring[0] != '\0';
        std::snprintf(body.payload, sizeof(body.payload), "%s", payload->valuestring);
    }
    const cJSON *await_item = cJSON_GetObjectItemCaseSensitive(root, "await_reply");
    if (await_item != nullptr) {
        if (!cJSON_IsBool(await_item)) {
            return false;
        }
        body.await_reply = cJSON_IsTrue(await_item);
    }
    *out = body;
    return true;
}

bool parseProtocolAccess(const cJSON *root, ProtocolAccessBody *out)
{
    if (!root || !out || !cJSON_IsObject(root)) {
        return false;
    }
    static const char *const kKeys[] = {"access", nullptr};
    if (http_reject_unknown(root, kKeys)) {
        return false;
    }
    const cJSON *acc = cJSON_GetObjectItemCaseSensitive(root, "access");
    if (!cJSON_IsString(acc) || acc->valuestring == nullptr) {
        return false;
    }
    ProtocolAccessMode parsed = ProtocolAccessMode::Operator;
    if (!rawAccessFromWire(acc->valuestring, &parsed)) {
        return false;
    }
    out->access = parsed;
    return true;
}

const char *rawAccessWire(ProtocolAccessMode access)
{
    switch (access) {
    case ProtocolAccessMode::Disabled:
        return "disabled";
    case ProtocolAccessMode::Operator:
        return "operator";
    case ProtocolAccessMode::All:
        return "all";
    }
    return "operator";
}

bool rawAccessFromWire(const char *wire, ProtocolAccessMode *out)
{
    if (!wire || !out) {
        return false;
    }
    if (std::strcmp(wire, "disabled") == 0) {
        *out = ProtocolAccessMode::Disabled;
        return true;
    }
    if (std::strcmp(wire, "operator") == 0) {
        *out = ProtocolAccessMode::Operator;
        return true;
    }
    if (std::strcmp(wire, "all") == 0) {
        *out = ProtocolAccessMode::All;
        return true;
    }
    return false;
}

size_t renderExposure(const pt::Exposure &ex, char *out, size_t cap)
{
    if (!out || cap < 8) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"gain\":%u,\"shutter\":%u,\"nd\":%u}", ex.gain, ex.shutter, ex.nd);
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderFault(uint8_t code, char *out, size_t cap)
{
    if (!out || cap < 8) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"code\":%u}", static_cast<unsigned>(code));
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderLanding(ccam::LandingMode mode, char *out, size_t cap)
{
    if (!out || cap < 12) {
        return 0;
    }
    const char *wire = mode == ccam::LandingMode::Soft ? "soft" : "just";
    const int n = std::snprintf(out, cap, "{\"mode\":\"%s\"}", wire);
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderStatusByte(uint8_t code, char *out, size_t cap)
{
    return renderFault(code, out, cap);
}

size_t renderVersion(const char *text, char *out, size_t cap)
{
    if (!out || cap < 16) {
        return 0;
    }
    const char *value = text ? text : "";
    size_t o = 0;
    out[o++] = '{';
    out[o++] = '"';
    out[o++] = 'v';
    out[o++] = 'e';
    out[o++] = 'r';
    out[o++] = 's';
    out[o++] = 'i';
    out[o++] = 'o';
    out[o++] = 'n';
    out[o++] = '"';
    out[o++] = ':';
    out[o++] = '"';
    for (size_t i = 0; value[i] != '\0' && o + 2 < cap; ++i) {
        const char c = value[i];
        if (c == '"' || c == '\\') {
            if (o + 2 >= cap) {
                return 0;
            }
            out[o++] = '\\';
        }
        out[o++] = c;
    }
    if (o + 2 >= cap) {
        return 0;
    }
    out[o++] = '"';
    out[o++] = '}';
    out[o] = '\0';
    return o;
}

size_t renderProtocolAccess(ProtocolAccessMode access, char *out, size_t cap)
{
    if (!out || cap < 16) {
        return 0;
    }
    const int n = std::snprintf(out, cap, "{\"access\":\"%s\"}", rawAccessWire(access));
    return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

size_t renderFrameReply(const FrameResult &result, char *out, size_t cap)
{
    if (!out || cap < 12) {
        return 0;
    }
    const char *reply = result.reply;
    size_t o = 0;
    out[o++] = '{';
    out[o++] = '"';
    out[o++] = 'r';
    out[o++] = 'e';
    out[o++] = 'p';
    out[o++] = 'l';
    out[o++] = 'y';
    out[o++] = '"';
    out[o++] = ':';
    out[o++] = '"';
    for (size_t i = 0; reply[i] != '\0' && o + 2 < cap; ++i) {
        const char c = reply[i];
        if (c == '"' || c == '\\') {
            if (o + 2 >= cap) {
                return 0;
            }
            out[o++] = '\\';
        }
        out[o++] = c;
    }
    if (o + 2 >= cap) {
        return 0;
    }
    out[o++] = '"';
    out[o++] = '}';
    out[o] = '\0';
    return o;
}

void formatReplyAscii(const uint8_t *rx, size_t n, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return;
    }
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < cap; ++i) {
        const uint8_t b = rx[i];
        if (b == '\r' || b == '\n') {
            continue;
        }
        out[o++] = (b >= 32 && b <= 126) ? static_cast<char>(b) : '.';
    }
    out[o] = '\0';
}

} // namespace diag_api