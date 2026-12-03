#pragma once

#include "devices/device_caps.hpp"

/**
 * Флаги capability контракта (x-capability) и их связь с ccam. Без ESP-заголовков:
 * хост-тесты собирают http_cap.cpp напрямую.
 */
enum class Cap {
    AbsoluteAim,
    AbsoluteAimSpeed,
    PresetMap,
    PresetOptions,
    LimitSet,
    LimitToggle,
    Tally,
    Fan,
    Wiper,
    Washer,
    Wireless,
    Option,
    TiltSpan,
    Heater,
    Defroster,
    AimControl,
    AimDisplayed,
    Optics,
    ExposureReading,
    Landing,
    HeadVersion,
    PowerCameraLink,
    HdDetail,
    Negative,
    Scan,
    Chroma,
    BlackShade,
    Synchro,
    BlackBalance,
    Paint,
    Genlock,
    Gamma,
    AgcCeiling,
    MasterDetail,
    Monitor,
    LensInterface,
    MenuLeftRight,
};

bool http_head_cap(const ccam::devices::PtCaps &caps, Cap cap);
bool http_cam_cap(const ccam::devices::CamCaps &caps, Cap cap);
