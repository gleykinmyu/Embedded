#pragma once

#include "cJSON.h"
#include "devices/integrated_ptz.hpp"
#include "devices/pt_device.hpp"
#include "http_motion_core.hpp"
#include "motion_axes.hpp"
#include "transport/types.hpp"

#include <cstddef>
#include <cstdint>

/**
 * Ядро REST aim/optics/presets: разбор тел и query, преобразование единиц,
 * составные последовательности, рендер JSON. Без esp_http_server и DeviceLock.
 */
namespace head_api {

constexpr uint16_t kDeviceUnitMax = 65535;

enum class AimViewKind : uint8_t { Control, Displayed };

struct AimTarget {
    uint16_t pan{0};
    uint16_t tilt{0};
};

struct OpticsTarget {
    bool zoom{false};
    bool focus{false};
    bool iris{false};
    uint16_t zoom_v{0};
    uint16_t focus_v{0};
    uint16_t iris_v{0};
};

struct OpticsReading {
    uint16_t zoom{0};
    uint16_t focus{0};
    uint16_t iris{0};
};

struct EnabledBody {
    bool enabled{false};
};

struct PresetPathBody {
    ccam::PrMode mode{ccam::PrMode::Normal};
};

struct PresetSpeedBody {
    ccam::PrSpeed speed{ccam::PrSpeed::Slow};
};

struct PresetSpeedTableBody {
    uint16_t value{0};
};

struct PresetState {
    uint8_t latest{0};
    bool active{false};

    void noteCommand(uint8_t number)
    {
        latest = number >= 1 && number <= 99 ? number : 0;
        active = latest != 0;
    }

    void noteReadback(uint8_t number)
    {
        active = active && number == latest;
        latest = number >= 1 && number <= 99 ? number : 0;
    }
};

/** Строгий сегмент пути пресета: 1..99, без ведущих нулей и хвоста. */
bool parsePresetPathSegment(const char *s, const char **rest, uint8_t *out_1_to_99);

/** query view=control|displayed; пусто → control. */
bool parseAimViewQuery(const char *query, AimViewKind *out, bool *invalid);

bool parseDeviceUnit(const cJSON *item, uint16_t *out);
bool parseAimTarget(const cJSON *root, AimTarget *out);
bool parseOpticsTarget(const cJSON *root, OpticsTarget *out);
bool parseEnabled(const cJSON *root, EnabledBody *out);
bool parsePresetPath(const cJSON *root, PresetPathBody *out);
bool parsePresetSpeed(const cJSON *root, PresetSpeedBody *out);
bool parsePresetSpeedTable(const cJSON *root, PresetSpeedTableBody *out);

/**
 * haltMotion → recallPreset → noteLatest; recall не вызывается при неуспешном halt.
 * Note вызывается только после успешной передачи #R.
 */
template <class Halt, class Recall, class Note>
ccam::Status recallSequence(Halt halt, Recall recall, Note note)
{
    const ccam::Status stop = halt();
    if (stop != ccam::Status::Ok) {
        return stop;
    }
    const ccam::Status status = recall();
    if (status == ccam::Status::Ok) {
        note();
    }
    return status;
}

/** STOP pan/tilt, setPT через IntegratedPtz. */
template <class StopAim, class SetPt>
ccam::Status absoluteAimSequence(StopAim stop_aim, SetPt set_pt)
{
    ccam::Status st = stop_aim();
    if (st != ccam::Status::Ok) {
        return st;
    }
    return set_pt();
}

struct OpticsPatchOutcome {
    ccam::Status status{ccam::Status::Ok};
    uint8_t applied{0}; /* bit0 zoom, bit1 focus, bit2 iris */
    int8_t failed{-1};
};

/** Остановка скоростного zoom/focus, затем оси zoom, focus, iris по порядку. */
template <class StopLensSpeed, class SetZoom, class SetFocus, class SetIris>
OpticsPatchOutcome applyOpticsPatch(const OpticsTarget &target, StopLensSpeed stop_lens_speed,
                                    SetZoom set_zoom, SetFocus set_focus, SetIris set_iris)
{
    OpticsPatchOutcome out;
    if (target.zoom || target.focus) {
        out.status = stop_lens_speed();
        if (out.status != ccam::Status::Ok) {
            return out;
        }
    }
    if (target.zoom) {
        out.status = set_zoom(target.zoom_v);
        if (out.status != ccam::Status::Ok) {
            out.failed = 0;
            return out;
        }
        out.applied = static_cast<uint8_t>(out.applied | 1u);
    }
    if (target.focus) {
        out.status = set_focus(target.focus_v);
        if (out.status != ccam::Status::Ok) {
            out.failed = 1;
            return out;
        }
        out.applied = static_cast<uint8_t>(out.applied | 2u);
    }
    if (target.iris) {
        out.status = set_iris(target.iris_v);
        if (out.status != ccam::Status::Ok) {
            out.failed = 2;
            return out;
        }
        out.applied = static_cast<uint8_t>(out.applied | 4u);
    }
    return out;
}

using GateVerdict = motion_api::GateVerdict;
using Refusal = motion_api::Refusal;

inline GateVerdict verdictOfGate(MotionGate gate, ccam::Status detail)
{
    return motion_api::verdictOfGate(gate, detail);
}

size_t renderAimReading(AimViewKind view, uint16_t pan, uint16_t tilt, char *out, size_t cap);
size_t renderAimTarget(const AimTarget &target, char *out, size_t cap);
size_t renderOpticsReading(const OpticsReading &reading, char *out, size_t cap);
size_t renderOpticsTarget(const OpticsTarget &target, char *out, size_t cap);
size_t renderEnabled(bool enabled, char *out, size_t cap);
size_t renderPresetList(const bool occupied[100], char *out, size_t cap);
size_t renderLatestPreset(uint8_t number, bool active, char *out, size_t cap);
size_t renderPresetNumber(uint8_t number, char *out, size_t cap);
size_t renderPresetPath(ccam::PrMode mode, char *out, size_t cap);
size_t renderPresetSpeed(ccam::PrSpeed speed, char *out, size_t cap);
size_t renderPresetSpeedTable(uint16_t value, char *out, size_t cap);
size_t renderOpticsPatchDetails(const OpticsPatchOutcome &outcome, char *out, size_t cap);

} // namespace head_api