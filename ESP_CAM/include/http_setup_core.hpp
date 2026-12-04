#pragma once

#include "cJSON.h"
#include "devices/device_caps.hpp"
#include "protocol/pt_types.hpp"

#include <cstddef>
#include <cstdint>

/**
 * Разбор тел setup/bridge/accessories и рендер ответов. Без esp_http_server.
 */
namespace setup_api {

enum class LimitApiState : uint8_t { Clear, Set };

struct LimitWriteBody {
    LimitApiState state{LimitApiState::Set};
};

struct PowerBody {
    bool off{false};
    bool has_camera_link{false};
    bool camera_link_enable{true};
};

struct AxisOrientationPatch {
    bool has_pan{false};
    bool has_tilt{false};
    bool has_zoom{false};
    bool has_focus{false};
    bool pan{false};
    bool tilt{false};
    bool zoom{false};
    bool focus{false};
};

struct TiltSpanBody {
    ccam::TiltRange range{ccam::TiltRange::Narrow};
};

struct FanBody {
    ccam::FanMode mode{ccam::FanMode::Auto};
};

struct WiperBody {
    ccam::WiperMode mode{ccam::WiperMode::Off};
};

struct BridgeModelsBody {
    ccam::devices::PtModelId head{ccam::devices::PtModelId::Ph350};
    ccam::devices::CameraModelId camera{ccam::devices::CameraModelId::E650};
};

struct NetworkBody {
    uint32_t address{0};
    uint32_t mask{0};
    uint32_t gateway{0};
    bool has_gateway{false};
};

/** Путь tilt_up | tilt_down | pan_left | pan_right. */
bool parseLimitAxisPath(const char *name, ccam::LimitAxis *out);

bool parseLimitWrite(const cJSON *root, LimitWriteBody *out);
bool parsePowerCommand(const cJSON *root, PowerBody *out);
bool parseAxisOrientationPatch(const cJSON *root, AxisOrientationPatch *out);
bool parseTiltSpan(const cJSON *root, TiltSpanBody *out);
bool parseFanMode(const cJSON *root, FanBody *out);
bool parseWiperMode(const cJSON *root, WiperBody *out);
bool parseBridgeModels(const cJSON *root, BridgeModelsBody *out);
bool parseNetworkConfig(const cJSON *root, NetworkBody *out);

/**
 * Строгий разбор IPv4: четыре десятичных октета 0..255, без пробелов по краям,
 * без ведущих нулей (кроме одной цифры «0»). первый октет — в младших битах, как ip4_addr_get_u32 на ESP32.
 */
bool parseIpv4Decimal(const char *s, uint32_t *out);
bool isContiguousSubnetMask(uint32_t mask);
bool isInterfaceAddress(uint32_t ip, uint32_t mask);
bool isSubnetGateway(uint32_t ip, uint32_t mask, uint32_t gateway);
void formatIpv4(uint32_t address, char *out, size_t cap);

const char *limitPathName(ccam::LimitAxis axis);
const char *limitStateName(LimitApiState state);
const char *limitIndicatorName(uint8_t raw); /* Ph350Ctrl::LimitState as uint8_t */

const char *headModelApiKey(ccam::devices::PtModelId id);
const char *cameraModelApiKey(ccam::devices::CameraModelId id);
bool headModelFromApi(const char *key, ccam::devices::PtModelId *out);
bool cameraModelFromApi(const char *key, ccam::devices::CameraModelId *out);

size_t renderLimitResult(ccam::LimitAxis axis, LimitApiState state, char *out, size_t cap);
size_t renderAxisOrientation(bool pan, bool tilt, bool zoom, bool focus, char *out, size_t cap);
size_t renderTiltSpan(ccam::TiltRange range, char *out, size_t cap);
size_t renderPowerAccepted(const PowerBody &cmd, char *out, size_t cap);
size_t renderBridgeModelsApplied(const BridgeModelsBody &models, const char *head_name,
                                 const char *cam_name, char *out, size_t cap);
size_t renderNetworkApplied(uint32_t address, uint32_t mask, uint32_t gateway, char *out,
                            size_t cap);

} // namespace setup_api