#pragma once

#include "cJSON.h"
#include "devices/pt_device.hpp"
#include "motion_axes.hpp"
#include "session_end.hpp"
#include "transport/types.hpp"

#include <cstddef>
#include <cstdint>

/**
 * Ядро REST-операций движения без esp_http_server, FreeRTOS и DeviceLock:
 * разбор тела, порядок осей, частичный успех, допуск, снимок состояния, JSON ответов.
 * Хост-тест tools/test_http_motion.cpp собирает его вместе с MotionAxes и фейковой шиной.
 * DeviceLock держит вызывающий (src/http_motion.cpp).
 */
namespace motion_api {

/** Срок одной скорости. Клиент повторяет команду раз в ~250 мс. */
constexpr int kLeaseMs = 800;
constexpr int64_t kLeaseUs = static_cast<int64_t>(kLeaseMs) * 1000;

constexpr size_t kAxisCount = 4;
/** Порядок отправки и порядок в ответах: pan, tilt, zoom, focus. */
inline constexpr pt::Axis kAxes[kAxisCount] = {
    pt::Axis::Pan, pt::Axis::Tilt, pt::Axis::Zoom, pt::Axis::Focus,
};
inline constexpr const char *kAxisNames[kAxisCount] = {"pan", "tilt", "zoom", "focus"};

enum class Delivery : uint8_t { Transmitted, Acknowledged };
const char *deliveryName(Delivery delivery);

/* ---- тело запросов ---- */

struct MotionCommand {
    bool present[kAxisCount]{};
    int8_t speed[kAxisCount]{};
};

/**
 * root — объект, уже без повторов ключей (http_parse_object).
 * Только pan/tilt/zoom/focus, хотя бы один, каждый — целое JSON-число −100..100.
 */
bool parseMotionCommand(const cJSON *root, MotionCommand *out);

inline bool startsMotion(const MotionCommand &cmd)
{
    for (size_t i = 0; i < kAxisCount; ++i) {
        if (cmd.present[i] && cmd.speed[i] != 0) {
            return true;
        }
    }
    return false;
}

/** Только "rate": целое 1..100. */
bool parseRate(const cJSON *root, uint8_t *out);

/* ---- применение осей ---- */

struct MotionOutcome {
    ccam::Status status{ccam::Status::Ok};
    /** Бит i — ось kAxes[i] уже передана (скорость или явный STOP). */
    uint8_t applied{0};
    /** Индекс оси, на которой остановились, или −1. */
    int8_t failed{-1};
};

/**
 * Оси по порядку pan, tilt, zoom, focus. Ненулевая скорость — drive(axis, speed, kLeaseUs),
 * ноль — явный STOP оси (drive(axis, 0, 0)). Пропущенная ось не трогается.
 * Первая ошибка прекращает передачу; откатов нет.
 * drive: ccam::Status(pt::Axis, int8_t speed, int64_t lease_us).
 */
template <class Drive>
MotionOutcome applyMotion(const MotionCommand &cmd, Drive drive)
{
    MotionOutcome out;
    for (size_t i = 0; i < kAxisCount; ++i) {
        if (!cmd.present[i]) {
            continue;
        }
        const int8_t speed = cmd.speed[i];
        const ccam::Status st = drive(kAxes[i], speed, speed != 0 ? kLeaseUs : 0);
        if (st != ccam::Status::Ok) {
            out.status = st;
            out.failed = static_cast<int8_t>(i);
            return out;
        }
        out.applied = static_cast<uint8_t>(out.applied | (1u << i));
    }
    return out;
}

/* ---- допуск ---- */

enum class Refusal : uint8_t { None, OtaBusy, Unauthorized, Device };

struct GateVerdict {
    Refusal kind{Refusal::None};
    /** Для Device: код устройства, никогда не Ok. */
    ccam::Status status{ccam::Status::Ok};
};

/**
 * Proceed -> None. OtaBusy -> 503 ota_busy. Denied -> 401 unauthorized.
 * HaltOpen (барьер) и Superseded -> Device/Io (503 device_io).
 * StopFailed -> Device с кодом остановки конца сессии (Io 503, Timeout 504, Nack 409).
 */
GateVerdict verdictOfGate(MotionGate gate, ccam::Status detail);

/* ---- stop ---- */

struct StopOutcome {
    bool ota_busy{false};
    ccam::Status status{ccam::Status::Ok};
};

/**
 * Полный STOP четырёх осей. Не проходит через gateMotion и поэтому не ждёт барьера:
 * успешный haltTracked его снимает. Во время OTA шина молчит: STOP уже выполнил
 * otaHalt до записи flash, новых скоростей нет.
 * Ожидающий конец сессии забирается до STOP: этот же STOP его обслуживает, второго
 * прохода сторожа не будет. Новый конец, пришедший во время STOP, остаётся.
 * take_end: bool(), halt: ccam::Status().
 */
template <class TakeEnd, class Halt>
StopOutcome runStop(bool ota_busy, TakeEnd take_end, Halt halt)
{
    StopOutcome out;
    if (ota_busy) {
        out.ota_busy = true;
        return out;
    }
    (void)take_end();
    out.status = halt();
    return out;
}

/* ---- home ---- */

struct HomeResult {
    ccam::Status status{ccam::Status::Ok};
    /**
     * Transmitted всегда: PH — #R без ответа, IntegratedPtz — setPT считает тишину нормой
     * и не сверяет ответ. Acknowledged появится, когда драйвер начнёт сверять.
     */
    Delivery delivery{Delivery::Transmitted};
    /** Номер latest preset после home или 0, если голова его не назвала. */
    uint8_t latest{0};
};

/** Вызывающий держит DeviceLock и уже прошёл допуск. halt -> goHome -> запрос latest preset. */
HomeResult homeSequence(MotionAxes &motion, ccam::devices::PtDeviceBase &head, MotionAxes::ClockUs now);

/* ---- снимок состояния осей для GET /api/status ---- */

enum class AxisState : uint8_t { Idle = 0, Moving, StopPending };
const char *axisStateName(AxisState state);
AxisState axisStateOf(MotionAxes::Mode mode);

struct MotionView {
    AxisState axes[kAxisCount]{};
    bool stop_failed{false};
};

/** Hold и Lease -> moving. Читать под DeviceLock. */
MotionView snapshotOf(const MotionAxes &motion);

/* ---- JSON ответов (без DeviceLock). Возврат 0 — буфер мал. ---- */

size_t renderMotionAccepted(const MotionCommand &cmd, char *out, size_t cap);
size_t renderStopAccepted(char *out, size_t cap);
size_t renderAck(Delivery delivery, char *out, size_t cap);
size_t renderRate(uint8_t rate, char *out, size_t cap);
/** {"applied_axes":[...],"failed_axis":"tilt"} для ErrorDetails. */
size_t renderMotionDetails(const MotionOutcome &outcome, char *out, size_t cap);

} // namespace motion_api
