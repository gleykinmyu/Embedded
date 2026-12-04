#pragma once

#include "cJSON.h"
#include "devices/ipt_device.hpp"
#include "protocol/pt_types.hpp"
#include "transport/types.hpp"

#include <cstddef>
#include <cstdint>

/**
 * Ядро REST раздела diagnostics (кроме esp_http_server и DeviceLock).
 * Host-тест: tools/test_http_diag.cpp.
 */
namespace diag_api {

enum class ProtocolAccessMode : uint8_t { Disabled, Operator, All };

struct HeadFrameBody {
    char command[17]{};
    char payload[25]{};
    bool has_payload{false};
    bool await_reply{true};
};

struct CameraFrameBody {
    char command[4]{};
    char payload[25]{};
    bool has_payload{false};
    bool await_reply{true};
};

struct ProtocolAccessBody {
    ProtocolAccessMode access{ProtocolAccessMode::Operator};
};

struct FrameResult {
    char reply[ccam::kCameraFrameMax + 1]{};
};

constexpr size_t kFrameReplyJsonCapacity = 2 * ccam::kCameraFrameMax + 20;

/**
 * Склейка command+payload как в PtDeviceBase::buildCommand; буквенное имя — начальные
 * буквы строки кадра после необязательного '#'. Блок: P,T,Z,F,I, PTS, RO.
 */
bool isBlockedVelocityHeadFrame(const char *command, const char *payload);

bool validHeadRawFrame(const char *command, const char *payload);

bool parseHeadFrame(const cJSON *root, HeadFrameBody *out);
bool parseCameraFrame(const cJSON *root, CameraFrameBody *out);
bool parseProtocolAccess(const cJSON *root, ProtocolAccessBody *out);

const char *rawAccessWire(ProtocolAccessMode access);
bool rawAccessFromWire(const char *wire, ProtocolAccessMode *out);

size_t renderExposure(const pt::Exposure &ex, char *out, size_t cap);
size_t renderFault(uint8_t code, char *out, size_t cap);
size_t renderLanding(ccam::LandingMode mode, char *out, size_t cap);
size_t renderStatusByte(uint8_t code, char *out, size_t cap);
size_t renderVersion(const char *text, char *out, size_t cap);
size_t renderProtocolAccess(ProtocolAccessMode access, char *out, size_t cap);
size_t renderFrameReply(const FrameResult &result, char *out, size_t cap);

void formatReplyAscii(const uint8_t *rx, size_t n, char *out, size_t cap);

} // namespace diag_api