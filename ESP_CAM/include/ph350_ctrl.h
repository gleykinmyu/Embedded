#pragma once

#include <atomic>

#include "devices/camera_device.hpp"
#include "devices/device_caps.hpp"
#include "devices/device_types.hpp"
#include "devices/ipt_device.hpp"
#include "devices/models/e600.hpp"
#include "devices/models/e650.hpp"
#include "devices/models/he130.hpp"
#include "devices/models/he870.hpp"
#include "devices/models/ph350.hpp"
#include "devices/models/ph360.hpp"
#include "devices/models/ue150.hpp"
#include "devices/pt_device.hpp"
#include "devices/pt_link_health.hpp"
#include "freertos_lock.h"
#include "http_head_core.hpp"
#include "http_motion_core.hpp"
#include "motion_axes.hpp"
#include "rs422_uart.h"
#include "transport/transport.hpp"
#include "transport/types.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace ph350_detail {

template <size_t A, size_t B>
struct Max2 {
    static constexpr size_t value = A > B ? A : B;
};

template <size_t A, size_t... Rest>
struct MaxN {
    static constexpr size_t value = Max2<A, MaxN<Rest...>::value>::value;
};

template <size_t A>
struct MaxN<A> {
    static constexpr size_t value = A;
};

} // namespace ph350_detail

/** Плата ETH01: UART RS-422 + lock + Transport + выбираемые PT/Cam модели. */
class Ph350Ctrl {
public:
    Ph350Ctrl();
    ~Ph350Ctrl();

    Ph350Ctrl(const Ph350Ctrl&) = delete;
    Ph350Ctrl& operator=(const Ph350Ctrl&) = delete;

    bool begin();

    ccam::devices::PtDeviceBase& pt() { return *pt_; }
    const ccam::devices::PtDeviceBase& pt() const { return *pt_; }

    ccam::devices::CameraDeviceBase& cam() { return *cam_; }
    const ccam::devices::CameraDeviceBase& cam() const { return *cam_; }

    ccam::devices::PtModelId ptModel() const { return pt_id_; }
    ccam::devices::CameraModelId camModel() const { return cam_id_; }

    /** Сменить модели (сразу + NVS). */
    struct ModelChange {
        enum class Result { Applied, Unsupported, StopFailed, StorageFailed };
        Result result;
        ccam::Status stop_status{ccam::Status::Ok};
    };
    ModelChange setModels(ccam::devices::PtModelId pt, ccam::devices::CameraModelId cam,
                          bool persist = true);

    ccam::devices::PtCaps ptCaps() const { return pt_->capabilities(); }
    ccam::devices::CamCaps camCaps() const { return cam_->capabilities(); }

    /** Watchdog #O (ccam::PtLinkHealth). Прямое чтение полей гоняется с задачей health. */
    const ccam::devices::PtLinkHealth& linkHealth() const { return health_; }
    ccam::devices::PtLinkHealth& linkHealth() { return health_; }

    /** Снимок полей, которые Status читает. Копирование короткое, без шины. */
    struct HealthView {
        bool alive{false};
        bool powered{false};
        bool optics_alive{false};
        bool cam_alive{false};
        bool cam_tx{false};
        uint8_t power_code{0xFF};
        uint8_t fail_count{0};
        uint8_t optics_fail{0};
        uint8_t cam_fail{0};
        char cam_id[24]{};
        bool head_error_valid{false};
        uint8_t head_error_code{0};
    };
    void copyHealth(HealthView &out) const;

    TaskHandle_t healthTaskHandle() const { return health_task_.load(); }
    void setSessionWatchReady() { session_watch_ready_ = true; }
    void noteHeadFault(uint8_t code);
    void clearHeadFault();

    /**
     * Состояние осей и барьер остановки для GET /api/status. Снимок обновляется под
     * DeviceLock при каждом изменении MotionAxes; чтение шину и DeviceLock не ждёт.
     */
    using MotionView = motion_api::MotionView;

    /**
     * Поколение объектов pt/cam. Читать только под DeviceLock.
     * Растёт, когда объекты действительно пересозданы.
     */
    uint32_t deviceEpoch() const { return device_epoch_; }

    /** UI/CLI скорость в %: 1=медленно .. 100=быстро (для ±move). */
    uint8_t defaultRate() const { return rate_.load(); }
    bool setDefaultRate(uint8_t rate_1_to_100, bool persist = true);

    /**
     * Под DeviceLock. Latest preset (RAM): номер последнего #S/#R, и флаг «голова ещё на нём».
     * Pan/Tilt/Zoom сбрасывают atLatest; номер остаётся.
     */
    uint8_t latestPreset() const { return preset_.latest; }
    bool atLatest() const { return preset_.active; }
    void noteLatestPreset(uint8_t preset_1_to_99);
    void noteLatestPresetReadback(uint8_t preset);
    /** Под DeviceLock после команды, способной изменить положение. */
    void notePossiblePresetMotion(ccam::Status status);

    /** Инверсии осей (NVS). */
    bool setAxisInvert(const pt::AxisInvert& inv, bool persist = true);
    const pt::AxisInvert& axisInvert() const { return pt_->axisInvert(); }

    /** Лимит стороны по последнему ответу #L/#LC (NVS). Unknown — ответа ещё не было. */
    enum class LimitState : uint8_t { Unknown = 0, Release = 1, Set = 2 };
    /** axis — логическая сторона, как в toggleLimitation/setLimitationControl. */
    bool noteLimit(ccam::LimitAxis axis, ccam::Limitation state);
    LimitState limitState(ccam::LimitAxis axis) const;

    struct StatusView {
        ccam::devices::PtModelId pt_model{};
        ccam::devices::CameraModelId cam_model{};
        ccam::devices::PtCaps pt_caps{};
        ccam::devices::CamCaps cam_caps{};
        char pt_label[32]{};
        char cam_label[32]{};
        pt::AxisInvert invert{};
        head_api::PresetState preset{};
        LimitState limit_up{};
        LimitState limit_down{};
        LimitState limit_left{};
        LimitState limit_right{};
    };
    void copyStatus(StatusView &status, HealthView &health, MotionView &motion) const;

    /** 1..100% + знак → int8_t для move() (−100..+100). */
    static int8_t rateToSigned(uint8_t rate_1_to_100, int sign);

    static constexpr pt::Axis kTrackedAxes[] = {
        pt::Axis::Pan, pt::Axis::Tilt, pt::Axis::Zoom, pt::Axis::Focus,
    };
    static constexpr pt::Axis kAimAxes[] = {pt::Axis::Pan, pt::Axis::Tilt};

    /**
     * lease_us == 0 — Hold, > 0 — Lease, < 0 при ненулевой скорости — Param.
     * speed == 0 — STOP.
     * Время читается уже под DeviceLock. Ok — UART TX завершён, не ответ головы.
     */
    ccam::Status driveAxis(pt::Axis axis, int8_t speed, int64_t lease_us = 0);
    ccam::Status stopAxis(pt::Axis axis);
    ccam::Status stopAxes(const pt::Axis *axes, size_t count);
    void expireMotion();
    /** Четыре оси, включая Idle. Неполный STOP оставляет globalStopOpen(). */
    ccam::Status haltMotion();
    bool globalStopOpen();
    /** Шесть осей. Состояние обновляется у pan/tilt/zoom/focus. */
    ccam::Status stopLegacy();
    /**
     * Home целиком: STOP четырёх осей, goHome головы, затем запрос latest preset (как раньше
     * в legacy). Вызывающий держит DeviceLock и уже прошёл допуск движения.
     * delivery — по факту драйвера; сейчас всегда transmitted.
     */
    motion_api::HomeResult goHome();

    /** halt → recall → noteLatestPreset (REST, legacy, CLI). */
    ccam::Status recallPreset(uint8_t preset_1_to_99);
    ccam::Status storePreset(uint8_t preset_1_to_99);
    ccam::Status deletePreset(uint8_t preset_1_to_99);
    /** STOP pan/tilt, setPT (IntegratedPtz), обновляет состояние пресета. */
    ccam::Status setAbsoluteAim(uint16_t pan, uint16_t tilt);
    ccam::Status setAbsoluteZoom(uint16_t zoom);

    static const char* statusText(ccam::Status st);

    /** Сериализует смену моделей и опрос #O. Повторный захват с той же задачи — no-op. */
    class DeviceLock {
    public:
        explicit DeviceLock(Ph350Ctrl& ctrl);
        ~DeviceLock();
        DeviceLock(const DeviceLock&) = delete;
        DeviceLock& operator=(const DeviceLock&) = delete;

    private:
        Ph350Ctrl& ctrl_;
        bool held_{false};
    };

private:
    static uint32_t nowMs();
    static int64_t nowUs();
    static bool otaHalt(void *ctx);
    static void healthTask(void* arg);
    void loadSettings();
    bool saveModels() const;
    uint8_t physLimitIndex(ccam::LimitAxis axis) const;
    void destroyDevices();
    /** При ошибке STOP объекты не уничтожаются. */
    ccam::Status constructDevices(ccam::devices::PtModelId pt, ccam::devices::CameraModelId cam,
                                  bool stop_previous = true);
    void startHealthTask();
    void publishHealth();
    void publishStatus(bool reset_health = false);
    /** Под DeviceLock после каждого изменения MotionAxes. */
    void publishMotion();

    static constexpr size_t kPtSize = ph350_detail::MaxN<
        sizeof(ccam::devices::Ph350Pt), sizeof(ccam::devices::Ph360Pt),
        sizeof(ccam::devices::Ph650Pt), sizeof(ccam::devices::Ph405Pt),
        sizeof(ccam::devices::He130Pt), sizeof(ccam::devices::He870Pt),
        sizeof(ccam::devices::Ue150Pt)>::value;
    static constexpr size_t kPtAlign = ph350_detail::MaxN<
        alignof(ccam::devices::Ph350Pt), alignof(ccam::devices::Ph360Pt),
        alignof(ccam::devices::Ph650Pt), alignof(ccam::devices::Ph405Pt),
        alignof(ccam::devices::He130Pt), alignof(ccam::devices::He870Pt),
        alignof(ccam::devices::Ue150Pt)>::value;
    static constexpr size_t kCamSize = ph350_detail::MaxN<
        sizeof(ccam::devices::E650Camera), sizeof(ccam::devices::E600Camera),
        sizeof(ccam::devices::He130Camera), sizeof(ccam::devices::He870Camera),
        sizeof(ccam::devices::Ue150Camera)>::value;
    static constexpr size_t kCamAlign = ph350_detail::MaxN<
        alignof(ccam::devices::E650Camera), alignof(ccam::devices::E600Camera),
        alignof(ccam::devices::He130Camera), alignof(ccam::devices::He870Camera),
        alignof(ccam::devices::Ue150Camera)>::value;

    FreertosLock lock_{};
    Rs422Uart uart_{};
    ccam::Transport bus_;

    alignas(kPtAlign) unsigned char pt_storage_[kPtSize]{};
    alignas(kCamAlign) unsigned char cam_storage_[kCamSize]{};
    ccam::devices::PtDeviceBase* pt_{nullptr};
    ccam::devices::CameraDeviceBase* cam_{nullptr};
    ccam::devices::PtModelId pt_id_{ccam::devices::PtModelId::Ph350};
    ccam::devices::CameraModelId cam_id_{ccam::devices::CameraModelId::E650};

    FreertosLock rate_lock_{};
    std::atomic<uint8_t> rate_{60};
    head_api::PresetState preset_{};
    pt::AxisInvert invert_{};
    /** По 2 бита на физическую #L-ось 1..4 (bit 2*(n-1)), значения LimitState. */
    uint8_t limits_{0};

    ccam::devices::PtLinkHealth health_{1000, 3};
    mutable portMUX_TYPE health_mux_ = portMUX_INITIALIZER_UNLOCKED;
    StatusView status_view_{};
    HealthView health_view_{};
    MotionView motion_view_{};
    SemaphoreHandle_t dev_mu_{};
    MotionAxes motion_{};
    uint32_t device_epoch_{0};
    std::atomic<TaskHandle_t> health_task_{nullptr};
    std::atomic<bool> session_watch_ready_{false};
    std::atomic<bool> health_run_{false};
    std::atomic<bool> health_alive_{false};
};
