#pragma once

#include "cJSON.h"
#include "devices/cam_menu_deps.hpp"
#include "devices/cam_param_ranges.hpp"
#include "devices/camera_device.hpp"
#include "devices/device_caps.hpp"
#include "devices/device_types.hpp"
#include "devices/osd_params.hpp"
#include "http_cap.hpp"
#include "transport/types.hpp"

#include <cstddef>
#include <cstdint>

/**
 * Ядро REST раздела camera (/api/camera/): разбор тел и query, каталог JSON, перевод семантических значений
 * в вызовы драйвера ccam, обход параметров для NDJSON. Без esp_http_server и DeviceLock:
 * хост-тест собирает файл вместе с ccam и cJSON. Шину здесь трогают только applyWrite,
 * readOsd, ValueStream::read и функции identity; вызывающий держит DeviceLock.
 */
namespace camera_api {

/** Ключ каталога ccam (CamParamCatalog) для параметра с телом CatalogValue. */
enum class CatalogKey : uint8_t {
    None,
    WhiteBalance, ///< ccam awc
    Scene,
    Shutter,
    Synchro,
    Gamma,
    AgcCeiling, ///< ccam agc_max
    MasterDetail, ///< ccam total_dtl
    Genlock,
    Bars, ///< ccam colorbar
};

/** Имя параметра в API (ключ в data.parameters каталога). */
const char *catalogName(CatalogKey key);
const ccam::devices::CamParamSpec *catalogSpec(const ccam::devices::CamParamCatalog &cat, CatalogKey key);
/** Параметр присутствует в каталоге модели: capability true или флага у параметра нет. */
bool parameterPresent(CatalogKey key, const ccam::devices::CamCaps &caps);

enum class WriteId : uint8_t {
    Shutter,
    SynchroScan,
    Gain,
    Iris,
    NdFilter,
    WhiteBalance,
    Chroma,
    PaintGain,
    PaintPedestal,
    Detail,
    HdDetail,
    MasterDetail,
    Gamma,
    NoiseReduction,
    Shading,
    Bars,
    Polarity,
    ScanMode,
    DigitalGain,
    MeteringArea,
    MeteringPeak,
    Scene,
    SceneMemory,
    Genlock,
    AgcCeiling,
    MonitorOutput,
    LensInterface,
    FocusMode,
};
constexpr size_t kWriteCount = 28;

/**
 * Таблица «операция → (ключ каталога, capability, схема тела)». Схема тела определяется
 * WriteId в parseWrite; ключ каталога нужен только у CatalogValue.
 */
struct WriteSpec {
    const char *tail; ///< путь после /api/camera/
    const char *operation; ///< operationId контракта
    WriteId id;
    CatalogKey catalog;
    bool cap_needed;
    Cap cap;
    const char *cap_key; ///< значение details.capability и x-capability
};

const WriteSpec *writeSpecs(size_t *count);
const WriteSpec *findWrite(const char *tail);

/** Модель и её возможности на момент разбора (снимок под DeviceLock). */
struct ModelView {
    ccam::devices::CameraModelId model{ccam::devices::CameraModelId::E650};
    ccam::devices::CamCaps caps{};
    int gain_min_db{0};
    int gain_max_db{0};
};

/** Разобранная запись. Поля читает applyWrite и renderWriteData. */
struct Command {
    WriteId id{WriteId::Shutter};
    bool has_choice{false}; ///< CatalogValue: true choice, false value
    char token[17]{};       ///< канонический токен каталога, scene token, код lens
    char token2[4]{};       ///< monitor: значение
    int32_t number{0};
    uint8_t digits{0};  ///< synchro: ширина hex
    uint8_t channel{0}; ///< 0 red, 1 blue, 2 master
    uint8_t mode{0};    ///< gain: 0 agc 1 manual; iris: 0 auto 1 manual; bars/scan: код
    bool flag{false};
};

struct ParseResult {
    bool ok{false};
    const char *field{nullptr}; ///< имя поля для details.field, если известно
};

ParseResult parseWrite(const WriteSpec &spec, const cJSON *root, const ModelView &view, Command *out);

/** Вызовы драйвера. Те же методы CameraDeviceBase, что у legacy on_cam. */
ccam::Status applyWrite(ccam::devices::CameraDeviceBase &cam, const Command &cmd);
/** data конверта: тело в канонической записи, без delivery (схема *Result его не допускает). */
size_t renderWriteData(const Command &cmd, char *out, size_t cap);

/* --- меню, клавиши, образцы баланса --- */

enum class MenuKeyId : uint8_t { Enter, Item, Yes, No, Left, Right };
bool parseMenuOpen(const cJSON *root, bool *open);
bool parseMenuKey(const cJSON *root, MenuKeyId *key);
/** left и right требуют capability menu_left_right. */
bool menuKeyNeedsLeftRight(MenuKeyId key);
/** Param, если Left/Right и модель не HE130 (единственный класс с DLT/DRT). */
ccam::Status pressMenuKey(ccam::devices::CameraDeviceBase &cam, MenuKeyId key);

/* --- OSD --- */

size_t osdItemCount();
/** Один элемент OsdDescriptor. 0 — не влез. */
size_t renderOsdItem(ccam::devices::CameraModelId model, size_t index, char *out, size_t cap);
/** value тела OsdWrite: строка 1..16 символов [0-9A-Za-z]. */
bool parseOsdWrite(const cJSON *root, char out[17]);
/** Имя + токен модели: канонический токен (две hex-цифры) в canon. */
bool osdTokenValid(const char *name, ccam::devices::CameraModelId model, const char *value, char canon[3]);

/** Хвост строки ответа камеры после последнего ':' (весь текст без двоеточия). */
const char *wireAfterColon(const char *raw);
/** Токен 1..16 символов [0-9A-Za-z]. */
bool tokenShape(const char *s);
/** requestOsd → токен. Io, если ответ не токен. */
ccam::Status readOsdToken(ccam::devices::CameraDeviceBase &cam, const char *name, char out[17]);
/** Код камеры Shutter «Synchro» в каталоге модели (gate shut:synchro); 0x0B по умолчанию. */
uint8_t synchroShutterCode(ccam::devices::CameraModelId model);

/* --- каталог --- */

/** Буфер под data каталога камеры и под один элемент OSD-каталога. Тест держит запас. */
constexpr size_t kCatalogBuf = 4096;
constexpr size_t kOsdItemBuf = 1536;

/** data для GET /api/camera/catalog. 0 — буфер мал. */
size_t renderCatalog(ccam::devices::CameraModelId model, const ccam::devices::CamCaps &caps, char *out, size_t cap);
/** Имя образца потока для ключа таблицы опроса ccam. nullptr — ключа в потоке нет. */
const char *sampleNameForKey(const char *poll_key);

/* --- NDJSON-поток --- */

enum class Scope : uint8_t { Full, Dependencies };
constexpr size_t kMaxNameFilter = 24;

struct NameFilter {
    const char *names[kMaxNameFilter]{};
    size_t count{0};
    bool active() const { return count > 0; }
    bool matches(const char *name) const;
};

/** Разобранный query values. Имена указывают в store; объект не копируется. */
struct ValuesQuery {
    Scope scope{Scope::Full};
    NameFilter filter;
    char store[528]{};

    ValuesQuery() = default;
    ValuesQuery(const ValuesQuery &) = delete;
    ValuesQuery &operator=(const ValuesQuery &) = delete;
};
/** scope=full|dependencies, name повторяется; неизвестный ключ, пустое значение, длина > 64 — false. */
bool parseValuesQuery(const char *query, ValuesQuery *out);

enum class SampleKind : uint8_t { Text, Number, Boolean, Error };

struct Sample {
    const char *name{nullptr};
    SampleKind kind{SampleKind::Error};
    char text[40]{};
    int32_t number{0};
    bool flag{false};
    ccam::Status status{ccam::Status::Ok};
};

enum class Phase : uint8_t { Primary, Dependent, Remaining };
enum class EndReason : uint8_t { None, CameraUnavailable, DeviceTimeout, DeviceIo, Buffer };

/** Поле error строки образца. */
const char *sampleErrorCode(ccam::Status st);

/** Подряд столько отказов Timeout/Io — связь считается потерянной, поток закрывается. */
constexpr unsigned kLinkFailStreak = 3;

/**
 * Обход таблицы опроса ccam. next() выбирает очередную запись по состоянию гейтов,
 * read() делает запрос под DeviceLock и заполняет Sample. Primary без вывода читаются тихо,
 * если от них зависят выбранные значения.
 */
class ValueStream {
public:
    ValueStream(ccam::devices::CameraModelId model, const ccam::devices::CamCaps &caps, Scope scope,
                const NameFilter *filter);

    bool next(size_t *index, bool *emit, Phase *phase, bool *phase_changed);
    void read(ccam::devices::CameraDeviceBase &cam, size_t index, Sample *out);

    bool linkFailed() const { return fail_streak_ >= kLinkFailStreak; }
    EndReason failReason() const;

private:
    bool wanted(const ccam::devices::CamMenuPollEntry &e) const;
    bool gateKnown(const char *gate) const;

    ccam::devices::CamCaps caps_;
    Scope scope_;
    const NameFilter *filter_;
    ccam::devices::CamMenuPrimaryState pst_{};
    bool gain_known_{false};
    bool iris_known_{false};
    bool shutter_known_{false};
    bool awc_known_{false};
    int gain_db_{0};
    bool deps_needed_{false};
    size_t pos_{0};
    int last_phase_{-1};
    unsigned fail_streak_{0};
    ccam::Status last_fail_{ccam::Status::Ok};
};

size_t renderStartLine(Scope scope, ccam::devices::CameraModelId model, char *out, size_t cap);
size_t renderPhaseLine(Phase phase, char *out, size_t cap);
size_t renderSampleLine(const Sample &sample, char *out, size_t cap);
size_t renderEndLine(bool complete, EndReason reason, char *out, size_t cap);

/* --- ответы identity --- */
size_t renderStringField(const char *key, const char *value, char *out, size_t cap);

bool catalogNdStepAllowed(int step);
bool catalogMeteringAreaAllowed(int index);
bool catalogDetailLevelAllowed(int level);

} // namespace camera_api
