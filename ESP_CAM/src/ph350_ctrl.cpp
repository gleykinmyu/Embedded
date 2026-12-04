#include "ph350_ctrl.h"

#include "device_guard.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "ota_busy.h"
#include "task_stacks.h"
#include "transport/types.hpp"

#include <cstdio>
#include <cstring>

static const char* TAG = "ph350";
static const char* TAG_BUS = "ccam";

uint32_t Ph350Ctrl::nowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
}

int64_t Ph350Ctrl::nowUs() {
    return esp_timer_get_time();
}

namespace {

void format_wire(const uint8_t* data, size_t len, char* out, size_t cap) {
    if (!out || cap == 0) {
        return;
    }
    size_t o = 0;
    for (size_t i = 0; i < len && o + 8 < cap; ++i) {
        const uint8_t b = data[i];
        int n = 0;
        if (b == ccam::kStx) {
            n = snprintf(out + o, cap - o, "%s", "<STX>");
        } else if (b == ccam::kEtx) {
            n = snprintf(out + o, cap - o, "%s", "<ETX>");
        } else if (b == ccam::kAck) {
            n = snprintf(out + o, cap - o, "%s", "<ACK>");
        } else if (b == ccam::kPtCr) {
            n = snprintf(out + o, cap - o, "%s", "<CR>");
        } else if (b == ccam::kPtPrefix) {
            n = snprintf(out + o, cap - o, "%s", "#");
        } else if (b >= 32 && b <= 126) {
            n = snprintf(out + o, cap - o, "%c", static_cast<char>(b));
        } else {
            n = snprintf(out + o, cap - o, "\\x%02X", b);
        }
        if (n <= 0) {
            break;
        }
        o += static_cast<size_t>(n);
    }
    out[o < cap ? o : cap - 1] = '\0';
}

void bus_trace(char dir, const uint8_t* data, size_t len) {
    char text[192];
    format_wire(data, len, text, sizeof(text));
    ESP_LOGI(TAG_BUS, "%cX len=%u %s", dir, static_cast<unsigned>(len), text);
}

constexpr char kNvsNs[] = "ph350";
constexpr char kKeyRate[] = "rate";
constexpr char kKeyInv[] = "invert"; // bit0 pan,1 tilt,2 zoom,3 focus
constexpr char kKeyPt[] = "pt_model";
constexpr char kKeyCam[] = "cam_model";
constexpr char kKeyLimits[] = "limits";
constexpr char kKeyModelConfig[] = "models";

struct ModelConfig {
    char pt[12];
    char cam[12];
    uint8_t limits;
};

bool finish_settings_write(nvs_handle_t handle, esp_err_t err) {
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "settings write failed: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool save_setting_byte(const char *key, uint8_t value) {
    nvs_handle_t handle{};
    const esp_err_t err = nvs_open(kNvsNs, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "settings open failed: %s", esp_err_to_name(err));
        return false;
    }
    return finish_settings_write(handle, nvs_set_u8(handle, key, value));
}

template <typename T>
T* place(void* storage, ccam::Transport& bus) {
    return new (storage) T(bus);
}

bool model_supported(ccam::devices::PtModelId pt, ccam::devices::CameraModelId cam) {
    using namespace ccam::devices;
    switch (pt) {
    case PtModelId::Ph350:
    case PtModelId::Ph360:
    case PtModelId::Ph650:
    case PtModelId::Ph405:
    case PtModelId::He130:
    case PtModelId::He870:
    case PtModelId::Ue150:
        break;
    default:
        return false;
    }
    switch (cam) {
    case CameraModelId::E650:
    case CameraModelId::E600:
    case CameraModelId::He130:
    case CameraModelId::He870:
    case CameraModelId::Ue150:
        break;
    default:
        return false;
    }
    return true;
}

} // namespace

Ph350Ctrl::DeviceLock::DeviceLock(Ph350Ctrl& ctrl) : ctrl_(ctrl) {
    if (ctrl_.dev_mu_ == nullptr) {
        return;
    }
    if (xSemaphoreGetMutexHolder(ctrl_.dev_mu_) == xTaskGetCurrentTaskHandle()) {
        return; /* уже держим — не брать повторно и не отдавать в деструкторе */
    }
    xSemaphoreTake(ctrl_.dev_mu_, portMAX_DELAY);
    held_ = true;
}

Ph350Ctrl::DeviceLock::~DeviceLock() {
    if (held_ && ctrl_.dev_mu_ != nullptr) {
        xSemaphoreGive(ctrl_.dev_mu_);
    }
}

Ph350Ctrl::Ph350Ctrl() : bus_(uart_, &Ph350Ctrl::nowMs, lock_) {
    dev_mu_ = xSemaphoreCreateMutex();
    constructDevices(pt_id_, cam_id_);
    publishStatus(true);
}

bool Ph350Ctrl::otaHalt(void *p)
{
    auto *self = static_cast<Ph350Ctrl *>(p);
    if (self == nullptr) {
        return false;
    }
    DeviceLock lock(*self);
    if (!maintenanceBegin()) {
        return false;
    }
    if (self->haltMotion() != ccam::Status::Ok) {
        maintenanceEnd();
        return false;
    }
    return true;
}

Ph350Ctrl::~Ph350Ctrl() {
    otaBindHalt(nullptr, nullptr);
    health_run_ = false;
    for (int i = 0; i < 80 && health_alive_; ++i) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    const bool forced = health_alive_;
    if (forced && health_task_ != nullptr) {
        ESP_LOGE(TAG, "health task stuck, deleting");
        vTaskDelete(health_task_.load());
        health_task_ = nullptr;
        health_alive_ = false;
    }
    destroyDevices();
    if (!forced && dev_mu_ != nullptr) {
        vSemaphoreDelete(dev_mu_);
        dev_mu_ = nullptr;
    }
}

void Ph350Ctrl::destroyDevices() {
    health_.bind(nullptr);
    health_.bindCam(nullptr);
    health_.reset();
    if (pt_) {
        pt_->~PtDeviceBase();
        pt_ = nullptr;
    }
    if (cam_) {
        cam_->~CameraDeviceBase();
        cam_ = nullptr;
    }
}

ccam::Status Ph350Ctrl::constructDevices(ccam::devices::PtModelId pt, ccam::devices::CameraModelId cam,
                                       bool stop_previous) {
    using namespace ccam::devices;
    DeviceLock guard(*this);
    if (stop_previous && pt_ != nullptr) {
        const ccam::Status halted = motion_.haltTracked(*pt_, &Ph350Ctrl::nowUs);
        publishMotion();
        if (halted != ccam::Status::Ok) {
            /* StopPending на старом объекте. Не уничтожать его и не менять модель. */
            return halted;
        }
    }

    destroyDevices();
    if (pt_id_ != pt) {
        preset_ = {};
    }
    pt_id_ = pt;
    cam_id_ = cam;

    switch (pt) {
    case PtModelId::Ph360:
        pt_ = place<Ph360Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::Ph650:
        pt_ = place<Ph650Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::Ph405:
        pt_ = place<Ph405Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::He130:
        pt_ = place<He130Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::He870:
        pt_ = place<He870Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::Ue150:
        pt_ = place<Ue150Pt>(&pt_storage_, bus_);
        break;
    case PtModelId::Ph350:
    case PtModelId::IntegratedPtz:
    case PtModelId::Generic:
    default:
        pt_id_ = PtModelId::Ph350;
        pt_ = place<Ph350Pt>(&pt_storage_, bus_);
        break;
    }

    switch (cam) {
    case CameraModelId::E600:
        cam_ = place<E600Camera>(&cam_storage_, bus_);
        break;
    case CameraModelId::He130:
        cam_ = place<He130Camera>(&cam_storage_, bus_);
        break;
    case CameraModelId::He870:
        cam_ = place<He870Camera>(&cam_storage_, bus_);
        break;
    case CameraModelId::Ue150:
        cam_ = place<Ue150Camera>(&cam_storage_, bus_);
        break;
    case CameraModelId::E650:
    case CameraModelId::Generic:
    default:
        cam_id_ = CameraModelId::E650;
        cam_ = place<E650Camera>(&cam_storage_, bus_);
        break;
    }

    pt_->setAxisInvert(invert_);
    health_.bind(pt_);
    health_.bindCam(cam_);
    device_epoch_ += 1;
    return ccam::Status::Ok;
}

void Ph350Ctrl::healthTask(void* arg) {
    auto* self = static_cast<Ph350Ctrl*>(arg);
    while (self->health_run_) {
        const uint32_t now = Ph350Ctrl::nowMs();
        uint32_t epoch = 0;
        ccam::devices::PtLinkHealth::PollStep next = ccam::devices::PtLinkHealth::PollStep::Idle;
        {
            DeviceLock guard(*self);
            epoch = self->device_epoch_;
            if (!otaIsBusy() && self->health_.powerDue(now)) {
                self->expireMotion();
                next = self->health_.stepPower(now);
            }
            if (next == ccam::devices::PtLinkHealth::PollStep::Idle) {
                self->publishHealth();
            }
        }
        if (next == ccam::devices::PtLinkHealth::PollStep::Optics) {
            DeviceLock guard(*self);
            const DeviceGuard gate = device_guard(epoch, self->device_epoch_, otaIsBusy());
            if (gate == DeviceGuard::EpochChanged || self->pt_ == nullptr) {
                next = ccam::devices::PtLinkHealth::PollStep::Idle;
            } else if (gate == DeviceGuard::OtaBusy) {
                /* Питание этого прохода уже записано в health_, оптика — ещё нет.
                   Не публиковать смешанный снимок: снаружи остаётся последний целый. */
                next = ccam::devices::PtLinkHealth::PollStep::Idle;
            } else {
                self->expireMotion();
                next = self->health_.stepOptics(now);
                if (next == ccam::devices::PtLinkHealth::PollStep::Idle) {
                    self->publishHealth();
                }
            }
        }
        if (next == ccam::devices::PtLinkHealth::PollStep::Cam) {
            DeviceLock guard(*self);
            const DeviceGuard gate = device_guard(epoch, self->device_epoch_, otaIsBusy());
            if (gate == DeviceGuard::Ok && self->cam_ != nullptr) {
                self->expireMotion();
                self->health_.stepCam(now);
                self->publishHealth();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    self->health_task_ = nullptr;
    self->health_alive_ = false;
    vTaskDelete(nullptr);
}

void Ph350Ctrl::publishHealth() {
    HealthView next{};
    next.alive = health_.alive();
    next.powered = health_.powered();
    next.optics_alive = health_.opticsAlive();
    next.cam_alive = health_.camAlive();
    next.cam_tx = health_.camTxLikely();
    next.power_code = health_.powerCode();
    next.fail_count = health_.failStreak();
    next.optics_fail = health_.opticsFailStreak();
    next.cam_fail = health_.camFailStreak();
    const char *id = health_.camId();
    if (id != nullptr) {
        snprintf(next.cam_id, sizeof(next.cam_id), "%s", id);
    }
    portENTER_CRITICAL(&health_mux_);
    next.head_error_valid = health_view_.head_error_valid;
    next.head_error_code = health_view_.head_error_code;
    health_view_ = next;
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::copyHealth(HealthView &out) const {
    portENTER_CRITICAL(&health_mux_);
    out = health_view_;
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::noteHeadFault(uint8_t code) {
    portENTER_CRITICAL(&health_mux_);
    health_view_.head_error_valid = true;
    health_view_.head_error_code = code;
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::clearHeadFault() {
    portENTER_CRITICAL(&health_mux_);
    health_view_.head_error_valid = false;
    health_view_.head_error_code = 0;
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::startHealthTask() {
    if (health_alive_) {
        return;
    }
    health_run_ = true;
    health_alive_ = true;
    health_.bind(pt_);
    TaskHandle_t task = nullptr;
    if (xTaskCreate(&Ph350Ctrl::healthTask, "pt_health", app_tasks::kPtHealthStackWords, this, 5,
                    &task) != pdPASS) {
        health_run_ = false;
        health_alive_ = false;
        ESP_LOGE(TAG, "health task failed");
        return;
    }
    health_task_.store(task);
}

bool Ph350Ctrl::begin() {
    if (!lock_.ok() || dev_mu_ == nullptr) {
        return false;
    }
    if (!uart_.open(ccam::kBaudRate)) {
        return false;
    }
    loadSettings();
    bus_.setTrace(&bus_trace);
    if (haltMotion() != ccam::Status::Ok) {
        ESP_LOGW(TAG, "initial axis stop incomplete");
    }
    otaBindHalt(&Ph350Ctrl::otaHalt, this);
    startHealthTask();
    ESP_LOGI(TAG, "ready pt=%s (%s) cam=%s (%s) rate=%u inv=p%u/t%u/z%u/f%u",
             pt_->modelLabel(), ccam::devices::ptModelKey(pt_id_), cam_->modelLabel(),
             ccam::devices::camModelKey(cam_id_), static_cast<unsigned>(defaultRate()),
             invert_.pan ? 1u : 0u, invert_.tilt ? 1u : 0u, invert_.zoom ? 1u : 0u,
             invert_.focus ? 1u : 0u);
    return true;
}

void Ph350Ctrl::loadSettings() {
    nvs_handle_t h{};
    if (nvs_open(kNvsNs, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, kKeyRate, &v) == ESP_OK && v >= 1 && v <= 100) {
        rate_ = v;
    }
    if (nvs_get_u8(h, kKeyInv, &v) == ESP_OK) {
        invert_.pan = (v & 0x01) != 0;
        invert_.tilt = (v & 0x02) != 0;
        invert_.zoom = (v & 0x04) != 0;
        invert_.focus = (v & 0x08) != 0;
    }
    ModelConfig models{};
    size_t model_size = sizeof(models);
    if (nvs_get_blob(h, kKeyModelConfig, &models, &model_size) != ESP_OK ||
        model_size != sizeof(models)) {
        // Compatibility with firmware that stored model identifiers and limits separately.
        models = {};
        size_t pt_len = sizeof(models.pt);
        size_t cam_len = sizeof(models.cam);
        (void)nvs_get_str(h, kKeyPt, models.pt, &pt_len);
        (void)nvs_get_str(h, kKeyCam, models.cam, &cam_len);
        (void)nvs_get_u8(h, kKeyLimits, &models.limits);
    }
    models.pt[sizeof(models.pt) - 1] = '\0';
    models.cam[sizeof(models.cam) - 1] = '\0';
    nvs_close(h);

    const auto pt = models.pt[0] != '\0' ? ccam::devices::ptModelFromKey(models.pt) : pt_id_;
    const auto cam = models.cam[0] != '\0' ? ccam::devices::camModelFromKey(models.cam) : cam_id_;
    const bool valid_models = model_supported(pt, cam) &&
        (models.pt[0] == '\0' || std::strcmp(models.pt, ccam::devices::ptModelKey(pt)) == 0) &&
        (models.cam[0] == '\0' || std::strcmp(models.cam, ccam::devices::camModelKey(cam)) == 0);
    if (!valid_models) {
        ESP_LOGW(TAG, "unsupported stored model pair: %s / %s", models.pt, models.cam);
        setAxisInvert(invert_, false);
        return;
    }
    limits_ = models.limits;
    if (pt != pt_id_ || cam != cam_id_) {
        // Boot has no prior controller state. STOP must use the selected protocol.
        (void)constructDevices(pt, cam, false);
        publishStatus(true);
    } else {
        setAxisInvert(invert_, false);
    }
}

bool Ph350Ctrl::saveModels() const {
    nvs_handle_t handle{};
    esp_err_t err = nvs_open(kNvsNs, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "model settings open failed: %s", esp_err_to_name(err));
        return false;
    }
    ModelConfig models{};
    std::snprintf(models.pt, sizeof(models.pt), "%s", ccam::devices::ptModelKey(pt_id_));
    std::snprintf(models.cam, sizeof(models.cam), "%s", ccam::devices::camModelKey(cam_id_));
    models.limits = limits_;
    err = nvs_set_blob(handle, kKeyModelConfig, &models, sizeof(models));
    return finish_settings_write(handle, err);
}

Ph350Ctrl::ModelChange Ph350Ctrl::setModels(ccam::devices::PtModelId pt,
                                          ccam::devices::CameraModelId cam, bool persist) {
    using Result = ModelChange::Result;
    if (!model_supported(pt, cam)) {
        return {Result::Unsupported};
    }
    DeviceLock guard(*this);
    const bool pt_changed = pt != pt_id_;
    if (pt_changed || cam != cam_id_) {
        const ccam::Status status = constructDevices(pt, cam);
        if (status != ccam::Status::Ok) {
            return {Result::StopFailed, status};
        }
        if (pt_changed) {
            /* Лимиты живут в головке: у другой модели они неизвестны. */
            limits_ = 0;
        }
        publishStatus(true);
    }
    if (persist && !saveModels()) {
        return {Result::StorageFailed};
    }
    ESP_LOGI(TAG, "models pt=%s cam=%s", ccam::devices::ptModelKey(pt_id_),
             ccam::devices::camModelKey(cam_id_));
    return {Result::Applied};
}

bool Ph350Ctrl::setDefaultRate(uint8_t rate_1_to_100, bool persist) {
    /* Запись rate синхронизируется отдельно от шины. */
    if (!rate_lock_.ok()) {
        return false;
    }
    BIF::LockGuard guard(rate_lock_);
    if (rate_1_to_100 < 1) {
        rate_1_to_100 = 1;
    }
    if (rate_1_to_100 > 100) {
        rate_1_to_100 = 100;
    }
    rate_.store(rate_1_to_100);
    return !persist || save_setting_byte(kKeyRate, rate_1_to_100);
}

void Ph350Ctrl::noteLatestPreset(uint8_t preset) {
    preset_.noteCommand(preset);
    publishStatus();
}

void Ph350Ctrl::noteLatestPresetReadback(uint8_t preset) {
    preset_.noteReadback(preset);
    publishStatus();
}

void Ph350Ctrl::notePossiblePresetMotion(ccam::Status status) {
    if (preset_.active && (status == ccam::Status::Ok || status == ccam::Status::Io ||
                           status == ccam::Status::Timeout)) {
        preset_.active = false;
        publishStatus();
    }
}

bool Ph350Ctrl::setAxisInvert(const pt::AxisInvert& inv, bool persist) {
    DeviceLock guard(*this);
    invert_ = inv;
    if (pt_ != nullptr) {
        pt_->setAxisInvert(invert_);
    }
    publishStatus();
    const uint8_t bits = static_cast<uint8_t>((inv.pan ? 0x01 : 0) | (inv.tilt ? 0x02 : 0) |
                                              (inv.zoom ? 0x04 : 0) | (inv.focus ? 0x08 : 0));
    return !persist || save_setting_byte(kKeyInv, bits);
}

uint8_t Ph350Ctrl::physLimitIndex(ccam::LimitAxis axis) const {
    using ccam::LimitAxis;
    switch (axis) {
    case LimitAxis::TiltUp:
        return invert_.tilt ? 1 : 0;
    case LimitAxis::TiltDown:
        return invert_.tilt ? 0 : 1;
    case LimitAxis::PanLeft:
        return invert_.pan ? 3 : 2;
    case LimitAxis::PanRight:
        return invert_.pan ? 2 : 3;
    }
    return 0xFF;
}

bool Ph350Ctrl::noteLimit(ccam::LimitAxis axis, ccam::Limitation state) {
    DeviceLock guard(*this);
    const uint8_t i = physLimitIndex(axis);
    if (i > 3) {
        return false;
    }
    const auto v = static_cast<uint8_t>(state == ccam::Limitation::Set ? LimitState::Set
                                                                        : LimitState::Release);
    limits_ = static_cast<uint8_t>((limits_ & ~(0x03u << (2 * i))) | (v << (2 * i)));
    publishStatus();
    return saveModels();
}

Ph350Ctrl::LimitState Ph350Ctrl::limitState(ccam::LimitAxis axis) const {
    const uint8_t i = physLimitIndex(axis);
    if (i > 3) {
        return LimitState::Unknown;
    }
    const uint8_t v = (limits_ >> (2 * i)) & 0x03u;
    return v <= 2 ? static_cast<LimitState>(v) : LimitState::Unknown;
}

int8_t Ph350Ctrl::rateToSigned(uint8_t rate_1_to_100, int sign) {
    if (rate_1_to_100 < 1) {
        rate_1_to_100 = 1;
    }
    if (rate_1_to_100 > 100) {
        rate_1_to_100 = 100;
    }
    return static_cast<int8_t>(sign < 0 ? -static_cast<int>(rate_1_to_100)
                                        : static_cast<int>(rate_1_to_100));
}

ccam::Status Ph350Ctrl::driveAxis(pt::Axis axis, int8_t speed, int64_t lease_us) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const bool velocity_allowed = session_watch_ready_ && !otaIsBusy();
    const bool can_leave_preset = speed != 0 && axis != pt::Axis::Focus &&
                                  velocity_allowed && !motion_.globalStopOpen();
    const ccam::Status st = motion_.drive(*pt_, &Ph350Ctrl::nowUs, axis, speed, lease_us, velocity_allowed);
    if (can_leave_preset) {
        notePossiblePresetMotion(st);
    }
    publishMotion();
    return st;
}

ccam::Status Ph350Ctrl::stopAxis(pt::Axis axis) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status st = motion_.stopAxis(*pt_, &Ph350Ctrl::nowUs, axis);
    publishMotion();
    return st;
}

ccam::Status Ph350Ctrl::stopAxes(const pt::Axis *axes, size_t count) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status st = motion_.stopAxes(*pt_, &Ph350Ctrl::nowUs, axes, count);
    publishMotion();
    return st;
}

void Ph350Ctrl::expireMotion() {
    DeviceLock guard(*this);
    if (otaIsBusy() || pt_ == nullptr) {
        return;
    }
    motion_.expire(*pt_, &Ph350Ctrl::nowUs);
    publishMotion();
}

ccam::Status Ph350Ctrl::haltMotion() {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status st = motion_.haltTracked(*pt_, &Ph350Ctrl::nowUs);
    publishMotion();
    return st;
}

bool Ph350Ctrl::globalStopOpen() {
    DeviceLock guard(*this);
    return motion_.globalStopOpen();
}

ccam::Status Ph350Ctrl::stopLegacy() {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status st = motion_.stopLegacy(*pt_, &Ph350Ctrl::nowUs);
    publishMotion();
    return st;
}

motion_api::HomeResult Ph350Ctrl::goHome() {
    DeviceLock guard(*this);
    motion_api::HomeResult result;
    if (pt_ == nullptr) {
        result.status = ccam::Status::Io;
        return result;
    }
    result = motion_api::homeSequence(motion_, *pt_, &Ph350Ctrl::nowUs);
    publishMotion();
    if (result.status == ccam::Status::Ok && pt_id_ == ccam::devices::PtModelId::Ph350) {
        noteLatestPreset(static_cast<ccam::devices::Ph350Pt *>(pt_)->homePreset());
    } else {
        notePossiblePresetMotion(result.status);
    }
    return result;
}

ccam::Status Ph350Ctrl::recallPreset(uint8_t preset_1_to_99) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    return head_api::recallSequence(
        [&] { return haltMotion(); },
        [&] {
            const ccam::Status status = pt_->recallPreset(preset_1_to_99);
            if (status != ccam::Status::Ok) {
                notePossiblePresetMotion(status);
            }
            return status;
        },
        [&] { noteLatestPreset(preset_1_to_99); });
}

ccam::Status Ph350Ctrl::storePreset(uint8_t preset_1_to_99) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    /* Сохранение пресета не двигает оси и не меняет Hold/Lease. */
    const ccam::Status st = pt_->savePreset(preset_1_to_99);
    if (st == ccam::Status::Ok) {
        noteLatestPreset(preset_1_to_99);
    }
    return st;
}

ccam::Status Ph350Ctrl::deletePreset(uint8_t preset_1_to_99) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status st = pt_->deletePreset(preset_1_to_99);
    if (st == ccam::Status::Ok && latestPreset() == preset_1_to_99) {
        noteLatestPreset(0);
    }
    return st;
}

ccam::Status Ph350Ctrl::setAbsoluteAim(uint16_t pan, uint16_t tilt) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    if (!pt_->capabilities().abs_pt) {
        return ccam::Status::Param;
    }
    auto *ipt = static_cast<ccam::devices::IntegratedPtzBase *>(pt_);
    return head_api::absoluteAimSequence(
        [&] { return stopAxes(kAimAxes, sizeof(kAimAxes) / sizeof(kAimAxes[0])); },
        [&] {
            const ccam::Status status = ipt->setPT(pt::PT{pan, tilt});
            notePossiblePresetMotion(status);
            return status;
        });
}

ccam::Status Ph350Ctrl::setAbsoluteZoom(uint16_t zoom) {
    DeviceLock guard(*this);
    if (pt_ == nullptr) {
        return ccam::Status::Io;
    }
    const ccam::Status status = pt_->setZoom(zoom);
    notePossiblePresetMotion(status);
    return status;
}

void Ph350Ctrl::publishStatus(bool reset_health) {
    StatusView next{};
    next.pt_model = pt_id_;
    next.cam_model = cam_id_;
    next.pt_caps = pt_->capabilities();
    next.cam_caps = cam_->capabilities();
    snprintf(next.pt_label, sizeof(next.pt_label), "%s", pt_->modelLabel());
    snprintf(next.cam_label, sizeof(next.cam_label), "%s", cam_->modelLabel());
    next.invert = invert_;
    next.preset = preset_;
    next.limit_up = limitState(ccam::LimitAxis::TiltUp);
    next.limit_down = limitState(ccam::LimitAxis::TiltDown);
    next.limit_left = limitState(ccam::LimitAxis::PanLeft);
    next.limit_right = limitState(ccam::LimitAxis::PanRight);
    portENTER_CRITICAL(&health_mux_);
    status_view_ = next;
    motion_view_ = motion_api::snapshotOf(motion_);
    if (reset_health) {
        health_view_ = {};
    }
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::publishMotion() {
    const MotionView next = motion_api::snapshotOf(motion_);
    portENTER_CRITICAL(&health_mux_);
    motion_view_ = next;
    portEXIT_CRITICAL(&health_mux_);
}

void Ph350Ctrl::copyStatus(StatusView &status, HealthView &health, MotionView &motion) const {
    portENTER_CRITICAL(&health_mux_);
    status = status_view_;
    health = health_view_;
    motion = motion_view_;
    portEXIT_CRITICAL(&health_mux_);
}

const char* Ph350Ctrl::statusText(ccam::Status st) {
    switch (st) {
    case ccam::Status::Ok:
        return "ok";
    case ccam::Status::Param:
        return "param";
    case ccam::Status::Io:
        return "io";
    case ccam::Status::Timeout:
        return "timeout";
    case ccam::Status::Nack:
        return "nack";
    case ccam::Status::Buffer:
        return "buffer";
    }
    return "?";
}
