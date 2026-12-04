#include "http_diag_core.hpp"

#include "http_json.h"

#include <cctype>
#include <climits>
#include <cstdio>
#include <cstring>

namespace diag_api {

namespace {

bool asciiLetter(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool alnumShape(const char *s, size_t max_len)
{
    if (!s) {
        return true;
    }
    for (size_t i = 0; s[i] != '\0'; ++i) {
        const char c = s[i];
        if (i >= max_len || !(asciiLetter(c) || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

bool cameraCommandShape(const char *s)
{
    return s && std::strlen(s) == 3 && asciiLetter(s[0]) && alnumShape(s, 3);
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

bool validHeadRawFrame(const char *command, const char *payload)
{
    return command && asciiLetter(command[0]) &&
           alnumShape(command, sizeof(HeadFrameBody::command) - 1) &&
           alnumShape(payload, sizeof(HeadFrameBody::payload) - 1);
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
    const cJSON *payload = cJSON_GetObjectItemCaseSensitive(root, "payload");
    if (!cJSON_IsString(cmd) || (payload && !cJSON_IsString(payload))) {
        return false;
    }
    const char *payload_text = payload ? payload->valuestring : nullptr;
    if (!validHeadRawFrame(cmd->valuestring, payload_text)) {
        return false;
    }
    HeadFrameBody body{};
    std::snprintf(body.command, sizeof(body.command), "%s", cmd->valuestring);
    if (payload_text && *payload_text) {
        body.has_payload = true;
        std::snprintf(body.payload, sizeof(body.payload), "%s", payload_text);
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
            !alnumShape(payload->valuestring, sizeof(body.payload) - 1)) {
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

namespace {

size_t renderTextObject(const char *key, const char *text, char *out, size_t cap)
{
    if (!out || cap == 0 || cap > INT_MAX) {
        return 0;
    }
    cJSON object{};
    object.type = cJSON_Object;
    cJSON field{};
    field.type = cJSON_String;
    field.string = const_cast<char *>(key);
    field.valuestring = const_cast<char *>(text ? text : "");
    object.child = &field;
    return cJSON_PrintPreallocated(&object, out, static_cast<int>(cap), false) ? std::strlen(out) : 0;
}

} // namespace

size_t renderVersion(const char *text, char *out, size_t cap)
{
    return renderTextObject("version", text, out, cap);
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
    return renderTextObject("reply", result.reply, out, cap);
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