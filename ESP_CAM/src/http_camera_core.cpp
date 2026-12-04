#include "http_camera_core.hpp"

#include "devices/models/he130.hpp"
#include "http_json.h"
#include "protocol/choice_lists.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace camera_api {

using ccam::Status;
using ccam::devices::CamCaps;
using ccam::devices::CamChoice;
using ccam::devices::CameraDeviceBase;
using ccam::devices::CameraModelId;
using ccam::devices::CamParamCatalog;
using ccam::devices::CamParamKind;
using ccam::devices::CamParamSpec;

namespace {

struct WireChoice {
    const char *wire;
    const char *label;
};

static const WireChoice kNdChoices[] = {
    {"0", "Clear"},
    {"1", "1/4"},
    {"2", "1/16"},
    {"3", "1/64"},
};

/* --- запись в буфер ------------------------------------------------------------------- */

class Out {
public:
    Out(char *buf, size_t cap) : buf_(buf), cap_(cap)
    {
        if (buf_ && cap_ > 0) {
            buf_[0] = '\0';
        } else {
            ok_ = false;
        }
    }

    void raw(const char *s)
    {
        if (!ok_ || !s) {
            return;
        }
        const size_t n = std::strlen(s);
        if (len_ + n >= cap_) {
            ok_ = false;
            return;
        }
        std::memcpy(buf_ + len_, s, n + 1);
        len_ += n;
    }

    void fmt(const char *f, ...)
    {
        if (!ok_) {
            return;
        }
        va_list ap;
        va_start(ap, f);
        const int n = std::vsnprintf(buf_ + len_, cap_ - len_, f, ap);
        va_end(ap);
        if (n < 0 || len_ + static_cast<size_t>(n) >= cap_) {
            ok_ = false;
            return;
        }
        len_ += static_cast<size_t>(n);
    }

    /** JSON-строка в кавычках. Байты >= 0x80 идут как есть (UTF-8). */
    void str(const char *s)
    {
        if (!ok_) {
            return;
        }
        if (!s) {
            s = "";
        }
        put('"');
        for (; *s != '\0' && ok_; ++s) {
            const unsigned char c = static_cast<unsigned char>(*s);
            if (c == '"' || c == '\\') {
                put('\\');
                put(static_cast<char>(c));
            } else if (c < 0x20) {
                fmt("\\u%04X", static_cast<unsigned>(c));
            } else {
                put(static_cast<char>(c));
            }
        }
        put('"');
    }

    size_t done() const { return ok_ ? len_ : 0; }

private:
    void put(char c)
    {
        if (!ok_ || len_ + 1 >= cap_) {
            ok_ = false;
            return;
        }
        buf_[len_++] = c;
        buf_[len_] = '\0';
    }

    char *buf_;
    size_t cap_;
    size_t len_{0};
    bool ok_{true};
};

bool equalsNoCase(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    for (; *a && *b; ++a, ++b) {
        char x = *a;
        char y = *b;
        if (x >= 'a' && x <= 'z') {
            x = static_cast<char>(x - 'a' + 'A');
        }
        if (y >= 'a' && y <= 'z') {
            y = static_cast<char>(y - 'a' + 'A');
        }
        if (x != y) {
            return false;
        }
    }
    return *a == *b;
}

bool isHexDigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

char upperHex(char c)
{
    return (c >= 'a' && c <= 'f') ? static_cast<char>(c - 'a' + 'A') : c;
}

void hex2(int value, char out[3])
{
    static const char digits[] = "0123456789ABCDEF";
    out[0] = digits[(value >> 4) & 0x0F];
    out[1] = digits[value & 0x0F];
    out[2] = '\0';
}

/* --- таблица записей ------------------------------------------------------------------ */

using CK = CatalogKey;

const WriteSpec kWrites[] = {
    {"shutter", "setShutter", WriteId::Shutter, CK::Shutter, false, Cap::Synchro, nullptr},
    {"synchro-scan", "setSynchroScan", WriteId::SynchroScan, CK::Synchro, true, Cap::Synchro, "synchro"},
    {"gain", "setGain", WriteId::Gain, CK::None, false, Cap::Synchro, nullptr},
    {"iris", "setIris", WriteId::Iris, CK::None, false, Cap::Synchro, nullptr},
    {"nd-filter", "setNdFilter", WriteId::NdFilter, CK::None, false, Cap::Synchro, nullptr},
    {"white-balance", "setWhiteBalance", WriteId::WhiteBalance, CK::WhiteBalance, false, Cap::Synchro, nullptr},
    {"chroma", "setChroma", WriteId::Chroma, CK::None, true, Cap::Chroma, "chroma"},
    {"paint/gain", "setPaintGain", WriteId::PaintGain, CK::None, true, Cap::Paint, "paint"},
    {"paint/pedestal", "setPaintPedestal", WriteId::PaintPedestal, CK::None, true, Cap::Paint, "paint"},
    {"detail", "setDetail", WriteId::Detail, CK::None, false, Cap::Synchro, nullptr},
    {"detail/hd", "setHdDetail", WriteId::HdDetail, CK::None, true, Cap::HdDetail, "hd_detail"},
    {"detail/master", "setMasterDetail", WriteId::MasterDetail, CK::MasterDetail, true, Cap::MasterDetail,
     "master_detail"},
    {"gamma", "setGamma", WriteId::Gamma, CK::Gamma, true, Cap::Gamma, "gamma"},
    {"noise-reduction", "setNoiseReduction", WriteId::NoiseReduction, CK::None, false, Cap::Synchro, nullptr},
    {"shading", "setShading", WriteId::Shading, CK::None, true, Cap::BlackShade, "black_shade"},
    {"bars", "setBars", WriteId::Bars, CK::Bars, false, Cap::Synchro, nullptr},
    {"polarity", "setPolarity", WriteId::Polarity, CK::None, true, Cap::Negative, "negative"},
    {"scan", "setScanMode", WriteId::ScanMode, CK::None, true, Cap::Scan, "scan"},
    {"digital-gain", "setDigitalGain", WriteId::DigitalGain, CK::None, false, Cap::Synchro, nullptr},
    {"metering/area", "setMeteringArea", WriteId::MeteringArea, CK::None, false, Cap::Synchro, nullptr},
    {"metering/peak", "setMeteringPeak", WriteId::MeteringPeak, CK::None, false, Cap::Synchro, nullptr},
    {"scene", "setScene", WriteId::Scene, CK::Scene, false, Cap::Synchro, nullptr},
    {"scene/memory", "setSceneMemory", WriteId::SceneMemory, CK::None, false, Cap::Synchro, nullptr},
    {"genlock", "setGenlock", WriteId::Genlock, CK::Genlock, true, Cap::Genlock, "genlock"},
    {"agc-ceiling", "setAgcCeiling", WriteId::AgcCeiling, CK::AgcCeiling, true, Cap::AgcCeiling,
     "agc_ceiling"},
    {"monitor", "setMonitorOutput", WriteId::MonitorOutput, CK::None, true, Cap::Monitor, "monitor"},
    {"lens-interface", "setLensInterface", WriteId::LensInterface, CK::None, true, Cap::LensInterface,
     "lens_interface"},
    {"focus", "setFocusMode", WriteId::FocusMode, CK::None, false, Cap::Synchro, nullptr},
};
static_assert(sizeof(kWrites) / sizeof(kWrites[0]) == kWriteCount, "write table");

/* --- разбор тел ----------------------------------------------------------------------- */

ParseResult bad(const char *field = nullptr)
{
    ParseResult r;
    r.ok = false;
    r.field = field;
    return r;
}

ParseResult good()
{
    ParseResult r;
    r.ok = true;
    return r;
}

bool onlyKeys(const cJSON *root, const char *k1, const char *k2 = nullptr, const char *k3 = nullptr)
{
    const char *keys[4] = {k1, k2, k3, nullptr};
    return !http_reject_unknown(root, keys);
}

bool intIn(const cJSON *root, const char *key, int lo, int hi, int *out)
{
    const cJSON *item = http_require(root, key, cJSON_Number);
    return item && http_json_int(item, out) && *out >= lo && *out <= hi;
}

const char *strOf(const cJSON *root, const char *key)
{
    const cJSON *item = http_require(root, key, cJSON_String);
    return item ? item->valuestring : nullptr;
}

bool boolOf(const cJSON *root, const char *key, bool *out)
{
    const cJSON *item = http_require(root, key, cJSON_True);
    if (!item) {
        return false;
    }
    *out = cJSON_IsTrue(item);
    return true;
}

/** Токен есть в списке choices; canon получает запись каталога (регистр каталога). */
bool findChoice(const CamParamSpec &spec, const char *token, const char **canon)
{
    if (spec.kind != CamParamKind::Choices || !spec.choices) {
        return false;
    }
    for (size_t i = 0; i < spec.choice_count; ++i) {
        if (equalsNoCase(spec.choices[i].wire, token)) {
            *canon = spec.choices[i].wire;
            return true;
        }
    }
    return false;
}

void copyToken(char *dst, size_t cap, const char *src)
{
    std::snprintf(dst, cap, "%s", src ? src : "");
}

ParseResult parseCatalogValue(const WriteSpec &spec, const cJSON *root, const ModelView &view, Command *out)
{
    if (!parameterPresent(spec.catalog, view.caps)) {
        return bad();
    }
    const CamParamCatalog &cat = ccam::devices::camParamCatalog(view.model);
    const CamParamSpec *ps = catalogSpec(cat, spec.catalog);
    if (!ps) {
        return bad();
    }
    if (ps->kind == CamParamKind::Choices) {
        if (!onlyKeys(root, "choice")) {
            return bad();
        }
        const char *token = strOf(root, "choice");
        if (!token || token[0] == '\0' || std::strlen(token) > 16) {
            return bad("choice");
        }
        const char *canon = nullptr;
        if (!findChoice(*ps, token, &canon)) {
            return bad("choice");
        }
        out->has_choice = true;
        copyToken(out->token, sizeof(out->token), canon);
        return good();
    }
    if (!onlyKeys(root, "value")) {
        return bad();
    }
    int value = 0;
    if (!intIn(root, "value", 0, 0x7FFFFFFF, &value) || static_cast<uint32_t>(value) < ps->min_u ||
        static_cast<uint32_t>(value) > ps->max_u) {
        return bad("value");
    }
    out->has_choice = false;
    out->number = value;
    out->digits = ps->hex_digits;
    return good();
}

bool tokenAlnum(const char *s, size_t max)
{
    if (!s || s[0] == '\0') {
        return false;
    }
    size_t n = 0;
    for (; s[n] != '\0'; ++n) {
        const char c = s[n];
        const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (!ok || n >= max) {
            return false;
        }
    }
    return true;
}

bool hexExact(const char *s, size_t min, size_t max)
{
    if (!s) {
        return false;
    }
    const size_t n = std::strlen(s);
    if (n < min || n > max) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!isHexDigit(s[i])) {
            return false;
        }
    }
    return true;
}

void copyUpperHex(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] != '\0' && i + 1 < cap; ++i) {
        dst[i] = upperHex(src[i]);
    }
    dst[i] = '\0';
}

/** Токен выбора «0»/«1» из Bars и Scene должен быть в каталоге модели. */
bool inCatalog(const CamParamCatalog &cat, CatalogKey key, const char *token)
{
    const CamParamSpec *ps = catalogSpec(cat, key);
    const char *canon = nullptr;
    return ps && findChoice(*ps, token, &canon);
}

const char *kChannelNames[] = {"red", "blue", "master"};

bool channelOf(const cJSON *root, bool allow_master, uint8_t *out)
{
    const char *name = strOf(root, "channel");
    if (!name) {
        return false;
    }
    const int count = allow_master ? 3 : 2;
    for (int i = 0; i < count; ++i) {
        if (std::strcmp(name, kChannelNames[i]) == 0) {
            *out = static_cast<uint8_t>(i);
            return true;
        }
    }
    return false;
}

} // namespace

/* --- каталог ccam ключи ---------------------------------------------------------------- */

const char *catalogName(CatalogKey key)
{
    switch (key) {
    case CatalogKey::WhiteBalance:
        return "white_balance";
    case CatalogKey::Scene:
        return "scene";
    case CatalogKey::Shutter:
        return "shutter";
    case CatalogKey::Synchro:
        return "synchro";
    case CatalogKey::Gamma:
        return "gamma";
    case CatalogKey::AgcCeiling:
        return "agc_ceiling";
    case CatalogKey::MasterDetail:
        return "master_detail";
    case CatalogKey::Genlock:
        return "genlock";
    case CatalogKey::Bars:
        return "bars";
    case CatalogKey::None:
        break;
    }
    return "";
}

const CamParamSpec *catalogSpec(const CamParamCatalog &cat, CatalogKey key)
{
    switch (key) {
    case CatalogKey::WhiteBalance:
        return &cat.awc;
    case CatalogKey::Scene:
        return &cat.scene;
    case CatalogKey::Shutter:
        return &cat.shutter;
    case CatalogKey::Synchro:
        return &cat.synchro;
    case CatalogKey::Gamma:
        return &cat.gamma;
    case CatalogKey::AgcCeiling:
        return &cat.agc_max;
    case CatalogKey::MasterDetail:
        return &cat.total_dtl;
    case CatalogKey::Genlock:
        return &cat.genlock;
    case CatalogKey::Bars:
        return &cat.colorbar;
    case CatalogKey::None:
        break;
    }
    return nullptr;
}

bool parameterPresent(CatalogKey key, const CamCaps &caps)
{
    switch (key) {
    case CatalogKey::Synchro:
        return caps.synchro;
    case CatalogKey::Gamma:
        return caps.gamma;
    case CatalogKey::AgcCeiling:
        return caps.agc_max;
    case CatalogKey::MasterDetail:
        return caps.total_dtl;
    case CatalogKey::Genlock:
        return caps.genlock;
    case CatalogKey::WhiteBalance:
    case CatalogKey::Scene:
    case CatalogKey::Shutter:
    case CatalogKey::Bars:
        return true;
    case CatalogKey::None:
        break;
    }
    return false;
}

const WriteSpec *writeSpecs(size_t *count)
{
    if (count) {
        *count = kWriteCount;
    }
    return kWrites;
}

const WriteSpec *findWrite(const char *tail)
{
    if (!tail) {
        return nullptr;
    }
    for (const WriteSpec &w : kWrites) {
        if (std::strcmp(w.tail, tail) == 0) {
            return &w;
        }
    }
    return nullptr;
}

/* --- каталог dec_u8 (одна точка валидации) --------------------------------------------- */

bool catalogNdStepAllowed(int step)
{
    if (step < 0 || step > 9) {
        return false;
    }
    const char digit = static_cast<char>('0' + step);
    for (const WireChoice &choice : kNdChoices) {
        if (choice.wire[0] == digit) {
            return true;
        }
    }
    return false;
}

bool catalogMeteringAreaAllowed(int index)
{
    return index == 0 || index == 1 || index == 5 || index == 6 || index == 7;
}

bool catalogDetailLevelAllowed(int level)
{
    return level >= 0 && level <= 2;
}

/* --- разбор записи --------------------------------------------------------------------- */

ParseResult parseWrite(const WriteSpec &spec, const cJSON *root, const ModelView &view, Command *out)
{
    if (!root || !out || !cJSON_IsObject(root)) {
        return bad();
    }
    *out = Command{};
    out->id = spec.id;
    int n = 0;
    bool b = false;
    switch (spec.id) {
    case WriteId::Shutter:
    case WriteId::SynchroScan:
    case WriteId::WhiteBalance:
    case WriteId::MasterDetail:
    case WriteId::Gamma:
    case WriteId::Genlock:
    case WriteId::AgcCeiling:
        return parseCatalogValue(spec, root, view, out);

    case WriteId::Gain: {
        if (!onlyKeys(root, "mode", "step")) {
            return bad();
        }
        const char *mode = strOf(root, "mode");
        if (!mode) {
            return bad("mode");
        }
        if (std::strcmp(mode, "agc") == 0) {
            if (cJSON_GetObjectItemCaseSensitive(root, "step") != nullptr) {
                return bad("step");
            }
            out->mode = 0;
            return good();
        }
        if (std::strcmp(mode, "manual") != 0) {
            return bad("mode");
        }
        if (!intIn(root, "step", view.gain_min_db, view.gain_max_db, &n)) {
            return bad("step");
        }
        out->mode = 1;
        out->number = n;
        return good();
    }
    case WriteId::Iris: {
        if (!onlyKeys(root, "mode", "position")) {
            return bad();
        }
        const char *mode = strOf(root, "mode");
        if (!mode) {
            return bad("mode");
        }
        if (std::strcmp(mode, "auto") == 0) {
            if (cJSON_GetObjectItemCaseSensitive(root, "position") != nullptr) {
                return bad("position");
            }
            out->mode = 0;
            return good();
        }
        if (std::strcmp(mode, "manual") != 0) {
            return bad("mode");
        }
        if (!intIn(root, "position", 0, 65535, &n)) {
            return bad("position");
        }
        out->mode = 1;
        out->number = n;
        return good();
    }
    case WriteId::NdFilter:
        if (!onlyKeys(root, "step")) {
            return bad();
        }
        if (!intIn(root, "step", 0, 9, &n)) {
            return bad("step");
        }
        if (!catalogNdStepAllowed(n)) {
            return bad("step");
        }
        out->number = n;
        return good();
    case WriteId::Chroma:
        if (!onlyKeys(root, "level")) {
            return bad();
        }
        if (!intIn(root, "level", -3, 3, &n)) {
            return bad("level");
        }
        out->number = n;
        return good();
    case WriteId::PaintGain:
    case WriteId::PaintPedestal:
        if (!onlyKeys(root, "channel", "offset")) {
            return bad();
        }
        if (!channelOf(root, spec.id == WriteId::PaintPedestal, &out->channel)) {
            return bad("channel");
        }
        if (!intIn(root, "offset", -30, 30, &n)) {
            return bad("offset");
        }
        out->number = n;
        return good();
    case WriteId::Detail:
    case WriteId::HdDetail:
        if (!onlyKeys(root, "level")) {
            return bad();
        }
        if (!intIn(root, "level", 0, 9, &n)) {
            return bad("level");
        }
        if (!catalogDetailLevelAllowed(n)) {
            return bad("level");
        }
        out->number = n;
        return good();
    case WriteId::NoiseReduction:
        if (!onlyKeys(root, "level")) {
            return bad();
        }
        if (!intIn(root, "level", 0, 2, &n)) {
            return bad("level");
        }
        out->number = n;
        return good();
    case WriteId::Shading:
        if (!onlyKeys(root, "enabled")) {
            return bad();
        }
        if (!boolOf(root, "enabled", &b)) {
            return bad("enabled");
        }
        out->flag = b;
        return good();
    case WriteId::Bars: {
        if (!onlyKeys(root, "mode")) {
            return bad();
        }
        const char *mode = strOf(root, "mode");
        if (!mode || (std::strcmp(mode, "picture") != 0 && std::strcmp(mode, "bars") != 0)) {
            return bad("mode");
        }
        out->mode = std::strcmp(mode, "bars") == 0 ? 1 : 0;
        char token[2] = {static_cast<char>('0' + out->mode), '\0'};
        if (!inCatalog(ccam::devices::camParamCatalog(view.model), CatalogKey::Bars, token)) {
            return bad("mode");
        }
        return good();
    }
    case WriteId::Polarity:
        if (!onlyKeys(root, "negative")) {
            return bad();
        }
        if (!boolOf(root, "negative", &b)) {
            return bad("negative");
        }
        out->flag = b;
        return good();
    case WriteId::ScanMode: {
        if (!onlyKeys(root, "mode")) {
            return bad();
        }
        const char *mode = strOf(root, "mode");
        if (!mode) {
            return bad("mode");
        }
        if (std::strcmp(mode, "field") == 0) {
            out->mode = 0;
        } else if (std::strcmp(mode, "frame") == 0) {
            out->mode = 1;
        } else if (std::strcmp(mode, "frame_2") == 0) {
            out->mode = 2;
        } else {
            return bad("mode");
        }
        return good();
    }
    case WriteId::DigitalGain:
        if (!onlyKeys(root, "level")) {
            return bad();
        }
        if (!intIn(root, "level", 0, 5, &n)) {
            return bad("level");
        }
        out->number = n;
        return good();
    case WriteId::MeteringArea:
        if (!onlyKeys(root, "index")) {
            return bad();
        }
        if (!intIn(root, "index", 0, 9, &n)) {
            return bad("index");
        }
        if (!catalogMeteringAreaAllowed(n)) {
            return bad("index");
        }
        out->number = n;
        return good();
    case WriteId::MeteringPeak:
        if (!onlyKeys(root, "balance")) {
            return bad();
        }
        if (!intIn(root, "balance", 0, 100, &n)) {
            return bad("balance");
        }
        out->number = n;
        return good();
    case WriteId::Scene: {
        if (!onlyKeys(root, "file")) {
            return bad();
        }
        if (!intIn(root, "file", 0, 3, &n)) {
            return bad("file");
        }
        char token[2] = {static_cast<char>('0' + n), '\0'};
        if (!inCatalog(ccam::devices::camParamCatalog(view.model), CatalogKey::Scene, token)) {
            return bad("file");
        }
        out->number = n;
        return good();
    }
    case WriteId::SceneMemory: {
        if (!onlyKeys(root, "token")) {
            return bad();
        }
        const char *token = strOf(root, "token");
        if (!tokenAlnum(token, 8)) {
            return bad("token");
        }
        copyToken(out->token, sizeof(out->token), token);
        return good();
    }
    case WriteId::MonitorOutput: {
        if (!onlyKeys(root, "page", "value")) {
            return bad();
        }
        const char *page = strOf(root, "page");
        const char *value = strOf(root, "value");
        if (!hexExact(page, 2, 2)) {
            return bad("page");
        }
        if (!hexExact(value, 1, 2)) {
            return bad("value");
        }
        copyUpperHex(out->token, sizeof(out->token), page);
        copyUpperHex(out->token2, sizeof(out->token2), value);
        return good();
    }
    case WriteId::LensInterface: {
        if (!onlyKeys(root, "code")) {
            return bad();
        }
        const char *code = strOf(root, "code");
        if (!hexExact(code, 2, 2)) {
            return bad("code");
        }
        copyUpperHex(out->token, sizeof(out->token), code);
        return good();
    }
    case WriteId::FocusMode:
        if (!onlyKeys(root, "automatic")) {
            return bad();
        }
        if (!boolOf(root, "automatic", &b)) {
            return bad("automatic");
        }
        out->flag = b;
        return good();
    }
    return bad();
}

/* --- запись в драйвер ------------------------------------------------------------------ */

Status applyWrite(CameraDeviceBase &cam, const Command &c)
{
    char hex[9] = {};
    switch (c.id) {
    case WriteId::Shutter:
        return cam.setShutterMode(static_cast<uint8_t>(std::atoi(c.token)));
    case WriteId::SynchroScan:
        std::snprintf(hex, sizeof(hex), "%0*X", static_cast<int>(c.digits ? c.digits : 3),
                      static_cast<unsigned>(c.number));
        return cam.setSynchroScan(hex);
    case WriteId::Gain:
        return c.mode == 0 ? cam.setAGC() : cam.setGain(c.number);
    case WriteId::Iris: {
        if (c.mode == 0) {
            return cam.setIrisAutoManual(ccam::IrisAutoManual::Auto);
        }
        Status st = cam.setIrisAutoManual(ccam::IrisAutoManual::Manual);
        if (st != Status::Ok) {
            return st;
        }
        return cam.setManualIris(static_cast<uint16_t>(c.number));
    }
    case WriteId::NdFilter:
        return cam.setFilter(static_cast<uint8_t>(c.number));
    case WriteId::WhiteBalance:
        return cam.setAwcMode(static_cast<uint8_t>(std::atoi(c.token)));
    case WriteId::Chroma:
        return cam.setChromaLevel(static_cast<ccam::Levels>(c.number + 3));
    case WriteId::PaintGain:
        hex2(c.number + 30, hex);
        return c.channel == 0 ? cam.setRGain(hex) : cam.setBGain(hex);
    case WriteId::PaintPedestal:
        hex2(c.number + 30, hex);
        if (c.channel == 0) {
            return cam.setRPedestal(hex);
        }
        return c.channel == 1 ? cam.setBPedestal(hex) : cam.setTPedestal(hex);
    case WriteId::Detail:
        return cam.setDetail(static_cast<uint8_t>(c.number));
    case WriteId::HdDetail:
        return cam.setHdDetail(static_cast<uint8_t>(c.number));
    case WriteId::MasterDetail:
        return cam.setTotalDtlLevel(c.token);
    case WriteId::Gamma:
        return cam.setGamma(c.token);
    case WriteId::NoiseReduction:
        return cam.setDnr3d(static_cast<uint8_t>(c.number));
    case WriteId::Shading:
        return cam.setBlackShadingCorrect(c.flag);
    case WriteId::Bars:
        return cam.setColorBar(c.mode ? ccam::ColorBarMode::ColorBar : ccam::ColorBarMode::Camera);
    case WriteId::Polarity:
        return cam.setNegPos(c.flag);
    case WriteId::ScanMode:
        return cam.setFieldFrame(static_cast<ccam::FieldFrameMode>(c.mode));
    case WriteId::DigitalGain:
        return cam.setDigitalGainUp(static_cast<uint8_t>(c.number));
    case WriteId::MeteringArea:
        return cam.setLightArea(static_cast<uint8_t>(c.number));
    case WriteId::MeteringPeak:
        hex2(c.number, hex);
        return cam.setLightPeakAvg(hex);
    case WriteId::Scene:
        return cam.setSceneFile(static_cast<uint8_t>(c.number));
    case WriteId::SceneMemory:
        return cam.selectScene(c.token);
    case WriteId::Genlock:
        return cam.setGenlockInput(c.token);
    case WriteId::AgcCeiling:
        return cam.setAgcMax(c.token);
    case WriteId::MonitorOutput:
        return cam.setMonitor(c.token, c.token2);
    case WriteId::LensInterface:
        return cam.lensContact(c.token);
    case WriteId::FocusMode:
        return cam.setAutoFocus(c.flag ? ccam::Switch::On : ccam::Switch::Off);
    }
    return Status::Param;
}

size_t renderWriteData(const Command &c, char *out, size_t cap)
{
    Out o(out, cap);
    switch (c.id) {
    case WriteId::Shutter:
    case WriteId::WhiteBalance:
    case WriteId::MasterDetail:
    case WriteId::Gamma:
    case WriteId::Genlock:
    case WriteId::AgcCeiling:
        o.raw("{\"choice\":");
        o.str(c.token);
        o.raw("}");
        break;
    case WriteId::SynchroScan:
        o.fmt("{\"value\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::Gain:
        if (c.mode == 0) {
            o.raw("{\"mode\":\"agc\"}");
        } else {
            o.fmt("{\"mode\":\"manual\",\"step\":%d}", static_cast<int>(c.number));
        }
        break;
    case WriteId::Iris:
        if (c.mode == 0) {
            o.raw("{\"mode\":\"auto\"}");
        } else {
            o.fmt("{\"mode\":\"manual\",\"position\":%d}", static_cast<int>(c.number));
        }
        break;
    case WriteId::NdFilter:
        o.fmt("{\"step\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::Chroma:
    case WriteId::Detail:
    case WriteId::HdDetail:
    case WriteId::NoiseReduction:
    case WriteId::DigitalGain:
        o.fmt("{\"level\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::PaintGain:
    case WriteId::PaintPedestal:
        o.fmt("{\"channel\":\"%s\",\"offset\":%d}", kChannelNames[c.channel], static_cast<int>(c.number));
        break;
    case WriteId::Shading:
        o.fmt("{\"enabled\":%s}", c.flag ? "true" : "false");
        break;
    case WriteId::Bars:
        o.fmt("{\"mode\":\"%s\"}", c.mode ? "bars" : "picture");
        break;
    case WriteId::Polarity:
        o.fmt("{\"negative\":%s}", c.flag ? "true" : "false");
        break;
    case WriteId::ScanMode:
        o.fmt("{\"mode\":\"%s\"}", c.mode == 0 ? "field" : (c.mode == 1 ? "frame" : "frame_2"));
        break;
    case WriteId::MeteringArea:
        o.fmt("{\"index\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::MeteringPeak:
        o.fmt("{\"balance\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::Scene:
        o.fmt("{\"file\":%d}", static_cast<int>(c.number));
        break;
    case WriteId::SceneMemory:
        o.raw("{\"token\":");
        o.str(c.token);
        o.raw("}");
        break;
    case WriteId::MonitorOutput:
        o.raw("{\"page\":");
        o.str(c.token);
        o.raw(",\"value\":");
        o.str(c.token2);
        o.raw("}");
        break;
    case WriteId::LensInterface:
        o.raw("{\"code\":");
        o.str(c.token);
        o.raw("}");
        break;
    case WriteId::FocusMode:
        o.fmt("{\"automatic\":%s}", c.flag ? "true" : "false");
        break;
    }
    return o.done();
}

/* --- меню ------------------------------------------------------------------------------ */

bool parseMenuOpen(const cJSON *root, bool *open)
{
    if (!root || !open || !cJSON_IsObject(root)) {
        return false;
    }
    const char *keys[] = {"open", nullptr};
    if (http_reject_unknown(root, keys)) {
        return false;
    }
    return boolOf(root, "open", open);
}

bool parseMenuKey(const cJSON *root, MenuKeyId *key)
{
    if (!root || !key || !cJSON_IsObject(root)) {
        return false;
    }
    const char *keys[] = {"key", nullptr};
    if (http_reject_unknown(root, keys)) {
        return false;
    }
    const char *name = strOf(root, "key");
    if (!name) {
        return false;
    }
    static const struct {
        const char *name;
        MenuKeyId id;
    } kKeys[] = {
        {"enter", MenuKeyId::Enter}, {"item", MenuKeyId::Item},   {"yes", MenuKeyId::Yes},
        {"no", MenuKeyId::No},       {"left", MenuKeyId::Left},   {"right", MenuKeyId::Right},
    };
    for (const auto &k : kKeys) {
        if (std::strcmp(k.name, name) == 0) {
            *key = k.id;
            return true;
        }
    }
    return false;
}

bool menuKeyNeedsLeftRight(MenuKeyId key)
{
    return key == MenuKeyId::Left || key == MenuKeyId::Right;
}

Status pressMenuKey(CameraDeviceBase &cam, MenuKeyId key)
{
    switch (key) {
    case MenuKeyId::Enter:
    case MenuKeyId::Item:
        return cam.itemSw();
    case MenuKeyId::Yes:
        return cam.yesSw();
    case MenuKeyId::No:
        return cam.noSw();
    case MenuKeyId::Left:
    case MenuKeyId::Right:
        if (cam.modelId() != CameraModelId::He130) {
            return Status::Param;
        }
        {
            auto &he = static_cast<ccam::devices::He130Camera &>(cam);
            return key == MenuKeyId::Left ? he.leftSw() : he.rightSw();
        }
    }
    return Status::Param;
}

/* --- OSD ------------------------------------------------------------------------------- */

size_t osdItemCount()
{
    size_t n = 0;
    (void)ccam::devices::osdParamTable(n);
    return n;
}

size_t renderOsdItem(CameraModelId model, size_t index, char *out, size_t cap)
{
    size_t count = 0;
    const ccam::devices::OsdParam *table = ccam::devices::osdParamTable(count);
    if (index >= count) {
        return 0;
    }
    const ccam::devices::OsdParam &p = table[index];
    Out o(out, cap);
    o.raw("{\"name\":");
    o.str(p.key);
    o.raw(",\"group\":");
    o.str(p.group);
    o.raw(",\"title\":");
    o.str(p.name);
    if (p.note) {
        o.raw(",\"note\":");
        o.str(p.note);
    }
    if (p.linear) {
        o.fmt(",\"kind\":\"linear\",\"minimum\":%u,\"maximum\":%u", static_cast<unsigned>(p.min_u),
              static_cast<unsigned>(p.max_u));
        if (p.bias != 0) {
            o.fmt(",\"bias\":%d", static_cast<int>(p.bias));
        }
        if (p.unit) {
            o.raw(",\"unit\":");
            o.str(p.unit);
        }
        if (p.end_lo) {
            o.raw(",\"low_label\":");
            o.str(p.end_lo);
        }
        if (p.end_hi) {
            o.raw(",\"high_label\":");
            o.str(p.end_hi);
        }
    } else {
        const CamChoice *choices = p.choices;
        size_t n = p.choice_count;
        if (p.agc) {
            if (ccam::devices::camUsesHeAgc(model)) {
                choices = ccam::catalog::kOsdAgcHe;
                n = sizeof(ccam::catalog::kOsdAgcHe) / sizeof(ccam::catalog::kOsdAgcHe[0]);
            } else {
                choices = ccam::catalog::kOsdAgcStudio;
                n = sizeof(ccam::catalog::kOsdAgcStudio) / sizeof(ccam::catalog::kOsdAgcStudio[0]);
            }
        }
        o.raw(",\"kind\":\"choices\",\"choices\":[");
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) {
                o.raw(",");
            }
            o.raw("{\"value\":");
            o.str(choices[i].wire);
            o.raw(",\"label\":");
            o.str(choices[i].label);
            o.raw("}");
        }
        o.raw("]");
    }
    o.raw("}");
    return o.done();
}

bool parseOsdWrite(const cJSON *root, char out[17])
{
    if (!root || !out || !cJSON_IsObject(root)) {
        return false;
    }
    const char *keys[] = {"value", nullptr};
    if (http_reject_unknown(root, keys)) {
        return false;
    }
    const char *value = strOf(root, "value");
    if (!tokenAlnum(value, 16)) {
        return false;
    }
    copyToken(out, 17, value);
    return true;
}

bool osdTokenValid(const char *name, CameraModelId model, const char *value, char canon[3])
{
    const ccam::devices::OsdParam *param = ccam::devices::osdParamByKey(name);
    return param && ccam::devices::osdParamWire(*param, model, value, canon);
}

const char *wireAfterColon(const char *raw)
{
    const char *wire = raw ? raw : "";
    for (const char *p = wire; *p; ++p) {
        if (*p == ':') {
            wire = p + 1;
        }
    }
    return wire;
}

bool tokenShape(const char *s)
{
    return tokenAlnum(s, 16);
}

Status readOsdToken(CameraDeviceBase &cam, const char *name, char out[17])
{
    const ccam::devices::OsdParam *param = ccam::devices::osdParamByKey(name);
    if (!param) {
        return Status::Param;
    }
    char raw[40] = {};
    const Status st = ccam::devices::getOsdParam(cam, name, raw, sizeof(raw));
    if (st != Status::Ok) {
        return st;
    }
    const char *wire = wireAfterColon(raw);
    if (!tokenShape(wire)) {
        return Status::Nack;
    }
    char canon[3] = {};
    if (!ccam::devices::osdParamWire(*param, cam.modelId(), wire, canon)) {
        return Status::Nack;
    }
    copyToken(out, 17, canon);
    return Status::Ok;
}

uint8_t synchroShutterCode(CameraModelId model)
{
    const auto &cat = ccam::devices::camParamCatalog(model);
    if (cat.shutter.kind == CamParamKind::Choices && cat.shutter.choices) {
        for (size_t i = 0; i < cat.shutter.choice_count; ++i) {
            const auto &ch = cat.shutter.choices[i];
            if (ch.label && ch.wire && std::strcmp(ch.label, "Synchro") == 0) {
                return static_cast<uint8_t>(std::strtoul(ch.wire, nullptr, 10));
            }
        }
    }
    return 0x0B;
}

/* --- каталог --------------------------------------------------------------------------- */

namespace {

struct SampleName {
    const char *key;
    const char *name;
};

const SampleName kSampleNames[] = {
    {"gain_mode", "gain_mode"},   {"shutter", "shutter"},       {"iris_am", "iris_mode"},
    {"awc", "white_balance"},     {"scene", "scene"},           {"iris", "iris"},
    {"gain_db", "gain_step"},     {"dig_gain", "digital_gain"}, {"agc_max", "agc_ceiling"},
    {"synchro", "synchro"},       {"atw", "osd.atw"},           {"r_gain", "red_gain"},
    {"b_gain", "blue_gain"},      {"r_ped", "red_pedestal"},    {"b_ped", "blue_pedestal"},
    {"light_peak", "metering_peak"}, {"light_area", "metering_area"}, {"t_ped", "master_pedestal"},
    {"airis", "osd.airis"},       {"chroma", "chroma"},         {"detail", "detail"},
    {"hd_detail", "hd_detail"},   {"total_dtl", "master_detail"}, {"gamma", "gamma"},
    {"knee", "osd.knee"},         {"cdnr", "osd.cdnr"},         {"dnr3d", "noise_reduction"},
    {"wclip", "osd.wclip"},       {"colorbar", "bars"},         {"filter", "nd"},
    {"af", "focus"},              {"fieldframe", "scan"},       {"negpos", "polarity"},
    {"genlock", "genlock"},       {"menu", "menu"},             {"model", "model"},
    {"version", "version"},
};

void renderSpec(Out &o, const CamParamSpec &s)
{
    if (s.kind == CamParamKind::HexRange) {
        o.fmt("{\"kind\":\"hex_range\",\"minimum\":%u,\"maximum\":%u,\"digits\":%u}",
              static_cast<unsigned>(s.min_u), static_cast<unsigned>(s.max_u), static_cast<unsigned>(s.hex_digits));
        return;
    }
    o.raw("{\"kind\":\"choices\",\"choices\":[");
    for (size_t i = 0; i < s.choice_count; ++i) {
        if (i > 0) {
            o.raw(",");
        }
        o.raw("{\"value\":");
        o.str(s.choices[i].wire);
        o.raw(",\"label\":");
        o.str(s.choices[i].label);
        o.raw("}");
    }
    o.raw("]}");
}

void renderWireChoices(Out &o, const WireChoice *items, size_t count)
{
    o.raw("{\"kind\":\"choices\",\"choices\":[");
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            o.raw(",");
        }
        o.raw("{\"value\":");
        o.str(items[i].wire);
        o.raw(",\"label\":");
        o.str(items[i].label);
        o.raw("}");
    }
    o.raw("]}");
}

static const WireChoice kDetailChoices[] = {
    {"0", "0"},
    {"1", "1"},
    {"2", "2"},
};

#define CCAM_AREA_WIRE(_, dec, wire, label) {wire, label},
static const WireChoice kMeteringChoices[] = {
    CCAM_FOR_EACH_LIGHT_AREA(CCAM_AREA_WIRE)
};
#undef CCAM_AREA_WIRE

} // namespace

const char *sampleNameForKey(const char *poll_key)
{
    if (!poll_key) {
        return nullptr;
    }
    for (const SampleName &s : kSampleNames) {
        if (std::strcmp(s.key, poll_key) == 0) {
            return s.name;
        }
    }
    return nullptr;
}

size_t renderCatalog(CameraModelId model, const CamCaps &caps, char *out, size_t cap)
{
    const CamParamCatalog &cat = ccam::devices::camParamCatalog(model);
    Out o(out, cap);
    o.raw("{\"camera\":");
    o.str(ccam::devices::camModelKey(model));
    o.raw(",\"parameters\":{");
    static const CatalogKey kOrder[] = {
        CatalogKey::WhiteBalance, CatalogKey::Scene,   CatalogKey::Shutter,
        CatalogKey::Synchro,      CatalogKey::Gamma,   CatalogKey::AgcCeiling,
        CatalogKey::MasterDetail, CatalogKey::Genlock, CatalogKey::Bars,
    };
    bool first = true;
    for (CatalogKey key : kOrder) {
        if (!parameterPresent(key, caps)) {
            continue;
        }
        const CamParamSpec *s = catalogSpec(cat, key);
        if (!s) {
            continue;
        }
        if (!first) {
            o.raw(",");
        }
        first = false;
        o.str(catalogName(key));
        o.raw(":");
        renderSpec(o, *s);
    }
    if (!first) {
        o.raw(",");
    }
    first = false;
    o.raw("\"detail\":");
    renderWireChoices(o, kDetailChoices, sizeof(kDetailChoices) / sizeof(kDetailChoices[0]));
    if (caps.hd_detail) {
        o.raw(",\"hd_detail\":");
        renderWireChoices(o, kDetailChoices, sizeof(kDetailChoices) / sizeof(kDetailChoices[0]));
    }
    if (caps.synchro) {
        o.raw(",\"nd\":");
        renderWireChoices(o, kNdChoices, sizeof(kNdChoices) / sizeof(kNdChoices[0]));
    }
    o.raw(",\"metering_area\":");
    renderWireChoices(o, kMeteringChoices, sizeof(kMeteringChoices) / sizeof(kMeteringChoices[0]));
    o.raw("},\"dependencies\":[");
    size_t n = 0;
    const ccam::devices::CamMenuPollEntry *deps = ccam::devices::camMenuDeps(n);
    first = true;
    for (size_t i = 0; i < n; ++i) {
        const char *name = sampleNameForKey(deps[i].key);
        if (!name || !ccam::devices::camMenuCapOk(deps[i].cap, caps)) {
            continue;
        }
        if (!first) {
            o.raw(",");
        }
        first = false;
        o.raw("{\"name\":");
        o.str(name);
        o.raw(",\"gate\":");
        o.str(deps[i].gate ? deps[i].gate : "");
        o.raw("}");
    }
    o.raw("]}");
    return o.done();
}

/* --- query и поток --------------------------------------------------------------------- */

bool NameFilter::matches(const char *name) const
{
    if (!name) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        if (std::strcmp(names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

namespace {

int hexVal(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

} // namespace

bool parseValuesQuery(const char *query, ValuesQuery *out)
{
    if (!out) {
        return false;
    }
    out->scope = Scope::Full;
    out->filter.count = 0;
    out->store[0] = '\0';
    bool scope_seen = false;
    size_t used = 0;
    const char *p = query ? query : "";
    while (*p != '\0') {
        const char *key = p;
        while (*p != '\0' && *p != '=' && *p != '&') {
            ++p;
        }
        const size_t key_len = static_cast<size_t>(p - key);
        if (*p != '=') {
            return false;
        }
        ++p;
        char *value = out->store + used;
        size_t vlen = 0;
        while (*p != '\0' && *p != '&') {
            char c = *p++;
            if (c == '%') {
                const int hi = hexVal(p[0]);
                const int lo = hi >= 0 ? hexVal(p[1]) : -1;
                if (hi < 0 || lo < 0) {
                    return false;
                }
                c = static_cast<char>((hi << 4) | lo);
                p += 2;
                if (c == '\0') {
                    return false;
                }
            } else if (c == '+') {
                c = ' ';
            }
            if (used + vlen + 2 >= sizeof(out->store)) {
                return false;
            }
            value[vlen++] = c;
        }
        value[vlen] = '\0';
        if (*p == '&') {
            ++p;
        }
        if (key_len == 5 && std::strncmp(key, "scope", 5) == 0) {
            if (scope_seen) {
                return false;
            }
            scope_seen = true;
            if (std::strcmp(value, "full") == 0) {
                out->scope = Scope::Full;
            } else if (std::strcmp(value, "dependencies") == 0) {
                out->scope = Scope::Dependencies;
            } else {
                return false;
            }
        } else if (key_len == 4 && std::strncmp(key, "name", 4) == 0) {
            if (vlen == 0 || vlen > 64 || out->filter.count >= kMaxNameFilter) {
                return false;
            }
            out->filter.names[out->filter.count++] = value;
            used += vlen + 1;
        } else {
            return false;
        }
    }
    return true;
}

const char *sampleErrorCode(Status st)
{
    switch (st) {
    case Status::Timeout:
        return "device_timeout";
    case Status::Io:
        return "device_io";
    case Status::Nack:
    case Status::Param:
        return "device_rejected";
    case Status::Buffer:
        return "buffer";
    case Status::Ok:
        break;
    }
    return "internal";
}

namespace {

using ccam::catalog::CameraCmd;
using ccam::devices::CamMenuBank;
using ccam::devices::CamMenuFmt;
using ccam::devices::CamMenuPhase;
using ccam::devices::CamMenuPollEntry;

void setText(Sample *s, const char *t)
{
    s->kind = SampleKind::Text;
    std::snprintf(s->text, sizeof(s->text), "%s", t ? t : "");
}

void setNumber(Sample *s, int32_t v)
{
    s->kind = SampleKind::Number;
    s->number = v;
}

void setBoolean(Sample *s, bool v)
{
    s->kind = SampleKind::Boolean;
    s->flag = v;
}

void setDecimalText(Sample *s, unsigned v)
{
    char buf[12];
    std::snprintf(buf, sizeof(buf), "%u", v);
    setText(s, buf);
}

void failSample(Sample *s, Status st)
{
    s->kind = SampleKind::Error;
    s->status = st == Status::Ok ? Status::Io : st;
}

bool isGatingPrimary(const CamMenuPollEntry &e)
{
    return std::strcmp(e.key, "gain_mode") == 0 || std::strcmp(e.key, "shutter") == 0 ||
           std::strcmp(e.key, "iris_am") == 0 || std::strcmp(e.key, "awc") == 0;
}

/** Код ORD/OBD/ORG/OBG/OTD: 00h=-30, 1Eh=0, 3Ch=+30. */
bool paintOffset(uint16_t code, int32_t *offset)
{
    if (code > 60) {
        return false;
    }
    *offset = static_cast<int32_t>(code) - 30;
    return true;
}

} // namespace

ValueStream::ValueStream(CameraModelId model, const CamCaps &caps, Scope scope, const NameFilter *filter)
    : caps_(caps), scope_(scope), filter_(filter)
{
    pst_.he_awc = ccam::devices::camMenuUsesHeAwc(model);
    pst_.shutter_synchro = synchroShutterCode(model);
    if (scope_ == Scope::Dependencies) {
        deps_needed_ = true;
    } else {
        size_t n = 0;
        const CamMenuPollEntry *tab = ccam::devices::camMenuPoll(n);
        for (size_t i = 0; i < n && !deps_needed_; ++i) {
            if (tab[i].phase == CamMenuPhase::Dep && ccam::devices::camMenuCapOk(tab[i].cap, caps_) &&
                wanted(tab[i])) {
                deps_needed_ = true;
            }
        }
    }
}

bool ValueStream::wanted(const CamMenuPollEntry &e) const
{
    const char *name = sampleNameForKey(e.key);
    if (!name) {
        return false;
    }
    if (filter_ && filter_->active()) {
        return filter_->matches(name);
    }
    return true;
}

bool ValueStream::gateKnown(const char *gate) const
{
    if (!gate || !gate[0]) {
        return true;
    }
    if (std::strncmp(gate, "iris:", 5) == 0) {
        return iris_known_;
    }
    if (std::strncmp(gate, "gain:", 5) == 0) {
        return gain_known_;
    }
    if (std::strncmp(gate, "shut:", 5) == 0) {
        return shutter_known_;
    }
    if (std::strncmp(gate, "awc:", 4) == 0) {
        return awc_known_;
    }
    return false;
}

bool ValueStream::next(size_t *index, bool *emit, Phase *phase, bool *phase_changed)
{
    size_t n = 0;
    const CamMenuPollEntry *tab = ccam::devices::camMenuPoll(n);
    while (pos_ < n) {
        const size_t idx = pos_++;
        const CamMenuPollEntry &e = tab[idx];
        if (!sampleNameForKey(e.key) || !ccam::devices::camMenuCapOk(e.cap, caps_)) {
            continue;
        }
        const bool named = wanted(e);
        bool em = false;
        Phase ph = Phase::Primary;
        if (e.phase == CamMenuPhase::Primary) {
            em = scope_ == Scope::Full && named;
            const bool quiet = !em && isGatingPrimary(e) && deps_needed_;
            if (!em && !quiet) {
                continue;
            }
            ph = Phase::Primary;
        } else if (e.phase == CamMenuPhase::Dep) {
            if (!named || !gateKnown(e.gate) || !ccam::devices::camMenuGateActive(e.gate, pst_)) {
                continue;
            }
            em = true;
            ph = Phase::Dependent;
        } else {
            if (scope_ != Scope::Full || !named) {
                continue;
            }
            em = true;
            ph = Phase::Remaining;
        }
        *index = idx;
        *emit = em;
        *phase = ph;
        *phase_changed = false;
        if (em) {
            *phase_changed = last_phase_ != static_cast<int>(ph);
            last_phase_ = static_cast<int>(ph);
        }
        return true;
    }
    return false;
}

EndReason ValueStream::failReason() const
{
    if (!linkFailed()) {
        return EndReason::None;
    }
    return last_fail_ == Status::Timeout ? EndReason::DeviceTimeout : EndReason::DeviceIo;
}

void ValueStream::read(CameraDeviceBase &cam, size_t index, Sample *out)
{
    size_t n = 0;
    const CamMenuPollEntry *tab = ccam::devices::camMenuPoll(n);
    *out = Sample{};
    if (index >= n) {
        out->name = "";
        failSample(out, Status::Param);
        return;
    }
    const CamMenuPollEntry &e = tab[index];
    out->name = sampleNameForKey(e.key);
    Status st = Status::Ok;
    uint8_t u8 = 0;
    uint16_t u16 = 0;
    const auto as_cam = static_cast<CameraCmd>(e.item);
    const auto as_osd = static_cast<ccam::catalog::OsdItem>(e.item);
    const auto as_vid = static_cast<ccam::catalog::VideoMenuItem>(e.item);
    char raw[40] = {};

    switch (e.fmt) {
    case CamMenuFmt::GainMode: {
        int db = 0;
        bool agc = false;
        st = cam.requestGain(db, agc);
        gain_known_ = st == Status::Ok;
        if (st == Status::Ok) {
            gain_db_ = db;
            pst_.gain_agc = agc;
            setText(out, agc ? "agc" : "manual");
        }
        break;
    }
    case CamMenuFmt::GainDb:
        /* Значение уже прочитано в GainMode: вторая выдача того же QGU не нужна. */
        if (gain_known_ && !pst_.gain_agc) {
            setNumber(out, gain_db_);
        } else {
            st = Status::Io;
        }
        break;
    case CamMenuFmt::TrackShutter:
        st = cam.requestShutter(u8);
        shutter_known_ = st == Status::Ok;
        if (st == Status::Ok) {
            pst_.shutter = u8;
            setDecimalText(out, u8);
        }
        break;
    case CamMenuFmt::IrisAm: {
        ccam::IrisAutoManual mode = ccam::IrisAutoManual::Manual;
        st = cam.requestIrisAutoManual(mode);
        iris_known_ = st == Status::Ok;
        if (st == Status::Ok) {
            pst_.iris_am = static_cast<uint8_t>(mode);
            setText(out, mode == ccam::IrisAutoManual::Auto ? "auto" : "manual");
        }
        break;
    }
    case CamMenuFmt::TrackAwc:
        st = cam.requestAwcMode(u8);
        awc_known_ = st == Status::Ok;
        if (st == Status::Ok) {
            pst_.awc = u8;
            setDecimalText(out, u8);
        }
        break;
    case CamMenuFmt::IrisNorm:
        st = cam.requestManualIris(u16);
        if (st == Status::Ok) {
            setNumber(out, u16);
        }
        break;
    case CamMenuFmt::Synchro:
        st = cam.requestSynchroScan(u16);
        if (st == Status::Ok) {
            setNumber(out, u16);
        }
        break;
    case CamMenuFmt::HexU16: {
        switch (as_cam) {
        case CameraCmd::RGain:
            st = cam.requestRGain(u16);
            break;
        case CameraCmd::BGain:
            st = cam.requestBGain(u16);
            break;
        case CameraCmd::RPedestal:
            st = cam.requestRPedestal(u16);
            break;
        case CameraCmd::BPedestal:
            st = cam.requestBPedestal(u16);
            break;
        case CameraCmd::TPedestal:
            st = cam.requestTPedestal(u16);
            break;
        default:
            st = Status::Param;
            break;
        }
        int32_t offset = 0;
        if (st == Status::Ok) {
            if (paintOffset(u16, &offset)) {
                setNumber(out, offset);
            } else {
                st = Status::Io;
            }
        }
        break;
    }
    case CamMenuFmt::DecU8:
        switch (as_cam) {
        case CameraCmd::SceneFile:
            st = cam.requestSceneFile(u8);
            if (st == Status::Ok) {
                setDecimalText(out, u8);
            }
            break;
        case CameraCmd::DigitalGainUp:
            st = cam.requestDigitalGainUp(u8);
            break;
        case CameraCmd::LightPeakAvg:
            st = cam.requestLightPeakAvg(u8);
            break;
        case CameraCmd::LightArea:
            st = cam.requestLightArea(u8);
            break;
        case CameraCmd::Detail:
            st = cam.requestDetail(u8);
            break;
        case CameraCmd::HdDetail:
            st = cam.requestHdDetail(u8);
            break;
        case CameraCmd::Dnr3d:
            st = cam.requestDnr3d(u8);
            break;
        case CameraCmd::FilterNd:
            st = cam.requestFilter(u8);
            break;
        default:
            st = Status::Param;
            break;
        }
        if (st == Status::Ok && out->kind == SampleKind::Error) {
            setNumber(out, u8);
        }
        break;
    case CamMenuFmt::ChromaSigned:
        st = cam.requestChromaLevel(u8);
        if (st == Status::Ok) {
            if (u8 <= 6) {
                setNumber(out, static_cast<int32_t>(u8) - 3);
            } else {
                st = Status::Io;
            }
        }
        break;
    case CamMenuFmt::AirisSigned:
    case CamMenuFmt::OsdWire:
    case CamMenuFmt::OsdHexU:
        st = cam.requestOsd(as_osd, raw, sizeof(raw));
        if (st == Status::Ok) {
            const char *wire = wireAfterColon(raw);
            if (tokenShape(wire)) {
                setText(out, wire);
            } else {
                st = Status::Io;
            }
        }
        break;
    case CamMenuFmt::VideoWire:
        st = cam.requestVideoMenu(as_vid, raw, sizeof(raw));
        if (st == Status::Ok) {
            const char *wire = wireAfterColon(raw);
            if (tokenShape(wire)) {
                setText(out, wire);
            } else {
                st = Status::Io;
            }
        }
        break;
    case CamMenuFmt::ColorBar: {
        ccam::ColorBarMode mode = ccam::ColorBarMode::Camera;
        st = cam.requestColorBar(mode);
        if (st == Status::Ok) {
            setText(out, mode == ccam::ColorBarMode::ColorBar ? "bars" : "picture");
        }
        break;
    }
    case CamMenuFmt::Switch: {
        ccam::Switch sw = ccam::Switch::Off;
        switch (as_cam) {
        case CameraCmd::AutoFocus:
            st = cam.requestAutoFocus(sw);
            break;
        case CameraCmd::NegPos:
            st = cam.requestNegPos(sw);
            break;
        case CameraCmd::MenuOnOff:
            st = cam.requestMenuOnOff(sw);
            break;
        default:
            st = Status::Param;
            break;
        }
        if (st == Status::Ok) {
            setBoolean(out, sw == ccam::Switch::On);
        }
        break;
    }
    case CamMenuFmt::FieldFrame: {
        ccam::FieldFrameMode mode = ccam::FieldFrameMode::Field;
        st = cam.requestFieldFrame(mode);
        if (st == Status::Ok) {
            setText(out, mode == ccam::FieldFrameMode::Field
                             ? "field"
                             : (mode == ccam::FieldFrameMode::Frame ? "frame" : "frame_2"));
        }
        break;
    }
    case CamMenuFmt::Model: {
        char text[24] = {};
        st = cam.requestModel(text, sizeof(text));
        if (st == Status::Ok) {
            setText(out, text);
        }
        break;
    }
    case CamMenuFmt::Version: {
        char text[24] = {};
        st = cam.requestSoftwareVersion(text, sizeof(text));
        if (st == Status::Ok) {
            setText(out, text);
        }
        break;
    }
    default:
        st = Status::Param;
        break;
    }

    if (st != Status::Ok || out->kind == SampleKind::Error) {
        failSample(out, st);
    }
    /* GainDb читает кэш, не шину: его отказ связь не показывает. */
    if (e.fmt == CamMenuFmt::GainDb) {
        return;
    }
    if (out->kind == SampleKind::Error && (out->status == Status::Timeout || out->status == Status::Io)) {
        ++fail_streak_;
        last_fail_ = out->status;
    } else {
        fail_streak_ = 0;
    }
}

/* --- строки потока --------------------------------------------------------------------- */

size_t renderStartLine(Scope scope, CameraModelId model, char *out, size_t cap)
{
    Out o(out, cap);
    o.fmt("{\"event\":\"start\",\"scope\":\"%s\",\"camera\":", scope == Scope::Full ? "full" : "dependencies");
    o.str(ccam::devices::camModelKey(model));
    o.raw("}\n");
    return o.done();
}

size_t renderPhaseLine(Phase phase, char *out, size_t cap)
{
    Out o(out, cap);
    const char *name = phase == Phase::Primary ? "primary" : (phase == Phase::Dependent ? "dependent" : "remaining");
    o.fmt("{\"event\":\"phase\",\"phase\":\"%s\"}\n", name);
    return o.done();
}

size_t renderSampleLine(const Sample &s, char *out, size_t cap)
{
    Out o(out, cap);
    o.raw("{\"event\":\"sample\",\"name\":");
    o.str(s.name);
    switch (s.kind) {
    case SampleKind::Text:
        o.raw(",\"value\":");
        o.str(s.text);
        break;
    case SampleKind::Number:
        o.fmt(",\"value\":%d", static_cast<int>(s.number));
        break;
    case SampleKind::Boolean:
        o.fmt(",\"value\":%s", s.flag ? "true" : "false");
        break;
    case SampleKind::Error:
        o.fmt(",\"error\":\"%s\"", sampleErrorCode(s.status));
        break;
    }
    o.raw("}\n");
    return o.done();
}

size_t renderEndLine(bool complete, EndReason reason, char *out, size_t cap)
{
    Out o(out, cap);
    if (complete) {
        o.raw("{\"event\":\"end\",\"complete\":true}\n");
        return o.done();
    }
    const char *why = "camera_unavailable";
    switch (reason) {
    case EndReason::DeviceTimeout:
        why = "device_timeout";
        break;
    case EndReason::DeviceIo:
        why = "device_io";
        break;
    case EndReason::Buffer:
        why = "buffer";
        break;
    case EndReason::CameraUnavailable:
    case EndReason::None:
        break;
    }
    o.fmt("{\"event\":\"end\",\"complete\":false,\"reason\":\"%s\"}\n", why);
    return o.done();
}

size_t renderStringField(const char *key, const char *value, char *out, size_t cap)
{
    Out o(out, cap);
    o.raw("{");
    o.str(key);
    o.raw(":");
    o.str(value);
    o.raw("}");
    return o.done();
}

} // namespace camera_api
