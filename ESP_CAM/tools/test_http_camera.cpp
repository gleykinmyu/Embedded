/**
 * Хост-тест REST раздела camera: таблица операций против контракта, разбор тел и каталога модели,
 * перевод значений в кадры камеры на фейковом транспорте, каталоги JSON, строки NDJSON.
 * Шина и устройство не нужны.
 */

#include "cJSON.h"
#include "devices/models/e600.hpp"
#include "devices/models/e650.hpp"
#include "devices/models/he130.hpp"
#include "devices/models/he870.hpp"
#include "devices/models/ue150.hpp"
#include "http_camera_core.hpp"
#include "http_cap.hpp"
#include "http_json.h"
#include "transport/transport.hpp"
#include "transport/types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace camera_api;
using ccam::Status;
using ccam::devices::CameraDeviceBase;
using ccam::devices::CameraModelId;
using ccam::devices::CamCaps;

namespace {

int g_fails = 0;
uint32_t g_ms = 0;

/** Часы тикают при каждом чтении: циклы ожидания Transport заканчиваются без реального времени. */
uint32_t now_ms() { return g_ms++; }

void expect(bool cond, const char *name)
{
    if (!cond) {
        std::printf("FAIL %s\n", name);
        ++g_fails;
    } else {
        std::printf("PASS %s\n", name);
    }
}

void expect_str(const std::string &got, const std::string &want, const std::string &name)
{
    if (got != want) {
        std::printf("FAIL %s: got [%s] want [%s]\n", name.c_str(), got.c_str(), want.c_str());
        ++g_fails;
    } else {
        std::printf("PASS %s\n", name.c_str());
    }
}

class DepthLock final : public BIF::ILockable {
public:
    int depth{0};
    int acquisitions{0};
    bool nested{false};

protected:
    void lock() override
    {
        nested |= depth != 0;
        ++depth;
        ++acquisitions;
    }
    void unlock() override { --depth; }
};

/** Камера на проводе: ACK на любую команду, ответ STX…ETX на запросы Qxx. */
class CamStream final : public BIF::IByteStream {
public:
    std::vector<std::string> frames;
    std::deque<std::string> chunks;
    std::vector<std::string> scripted_reply; // Override the UART response for one exchange.
    std::set<std::string> silent;                ///< cmd3 без ответа вообще (нет ACK)
    std::map<std::string, std::string> answers;  ///< кадр целиком или cmd3 → payload
    bool all_silent{false};
    unsigned write_echo_delay{0}; ///< пустых read() до выдачи STX…ETX эха после ACK
    std::string pending_echo;
    unsigned pending_echo_reads{0};

    size_t write(const uint8_t *data, size_t size) override
    {
        std::string text(reinterpret_cast<const char *>(data), size);
        if (!text.empty() && static_cast<uint8_t>(text.front()) == ccam::kStx) {
            text.erase(0, 1);
        }
        if (!text.empty() && static_cast<uint8_t>(text.back()) == ccam::kEtx) {
            text.pop_back();
        }
        frames.push_back(text);
        if (scripted_reply.empty()) {
            react(text);
        } else {
            chunks.assign(scripted_reply.begin(), scripted_reply.end());
            scripted_reply.clear();
        }
        return size;
    }
    size_t read(uint8_t *buffer, size_t max_size) override
    {
        if (chunks.empty() && pending_echo_reads > 0) {
            if (--pending_echo_reads == 0 && !pending_echo.empty()) {
                chunks.push_back(pending_echo);
                pending_echo.clear();
            }
            return 0;
        }
        if (chunks.empty()) {
            return 0;
        }
        std::string &front = chunks.front();
        const size_t n = front.size() < max_size ? front.size() : max_size;
        std::memcpy(buffer, front.data(), n);
        front.erase(0, n);
        if (front.empty()) {
            chunks.pop_front();
        }
        return n;
    }
    size_t available() const override { return chunks.empty() ? 0 : chunks.front().size(); }
    size_t availableForWrite() const override { return 64; }
    void purge() override { chunks.clear(); }
    void purgeOutput() override {}
    bool flushTx() override { return true; }
    void flush() override {}
    bool open(uint32_t) override { return true; }
    void close() override {}
    bool isOpen() override { return true; }
    Status getStatus() override { return Status::OK; }
    void clearErrors() override {}

private:
    static std::string default_answer(const std::string &frame)
    {
        static const std::map<std::string, std::string> kDefault = {
            {"QGU", "OGU:0D"}, {"QSH", "OSH:B"},  {"QRS", "ORS:0"},  {"QAW", "OAW:2"},     {"QSF", "OSF:1"},
            {"QRV", "ORV:200"}, {"QDG", "ODG:2"}, {"QMS", "OMS:0A0"}, {"QGR", "OGR:1E"},   {"QGB", "OGB:20"},
            {"QRD", "ORD:1E"}, {"QBD", "OBD:1E"}, {"QTD", "OTD:1E"}, {"QPA", "OPA:32"},    {"QAR", "OAR:1"},
            {"QDT", "ODT:3"},  {"QHD", "OHD:2"},  {"QDD", "ODD:1"},  {"QBR", "OBR:0"},     {"QFT", "OFT:1"},
            {"QAF", "OAF:1"},  {"QFF", "OFF:2"},  {"QNP", "ONP:1"},  {"QUS", "OUS:0"},     {"QID", "OID:AW-E650"},
            {"QSV", "OSV:1.23"}, {"QCG", "OCG:05"},
        };
        const std::string cmd = frame.substr(0, 3);
        if (cmd == "QSD" && frame.size() >= 6) {
            return "OSD:" + frame.substr(4) + ":01";
        }
        if (cmd == "QSA" && frame.size() >= 6) {
            return "OSA:" + frame.substr(4) + ":1";
        }
        const auto it = kDefault.find(cmd);
        return it == kDefault.end() ? std::string() : it->second;
    }

    void react(const std::string &text)
    {
        const std::string cmd = text.substr(0, 3);
        if (all_silent || silent.count(cmd)) {
            return;
        }
        if (cmd[0] != 'Q') {
            chunks.push_back("\x06");
            std::string echo_body = text;
            const auto full = answers.find(text);
            const auto short_key = answers.find(cmd);
            if (full != answers.end()) {
                echo_body = full->second;
            } else if (short_key != answers.end()) {
                echo_body = short_key->second;
            }
            const std::string echo = std::string("\x02") + echo_body + "\x03";
            if (write_echo_delay > 0) {
                pending_echo = echo;
                pending_echo_reads = write_echo_delay;
            } else {
                chunks.push_back(echo);
            }
            return;
        }
        std::string payload;
        const auto full = answers.find(text);
        const auto short_key = answers.find(cmd);
        if (full != answers.end()) {
            payload = full->second;
        } else if (short_key != answers.end()) {
            payload = short_key->second;
        } else {
            payload = default_answer(text);
        }
        if (payload.empty()) {
            return;
        }
        chunks.push_back("\x06");
        chunks.push_back(std::string("\x02") + payload + "\x03");
    }
};

struct Rig {
    DepthLock lock;
    CamStream stream;
    ccam::Transport bus;
    std::unique_ptr<CameraDeviceBase> cam;
    CameraModelId id;

    explicit Rig(CameraModelId model) : bus(stream, &now_ms, lock), id(model)
    {
        using namespace ccam::devices;
        switch (model) {
        case CameraModelId::E600:
            cam.reset(new E600Camera(bus));
            break;
        case CameraModelId::He130:
            cam.reset(new He130Camera(bus));
            break;
        case CameraModelId::He870:
            cam.reset(new He870Camera(bus));
            break;
        case CameraModelId::Ue150:
            cam.reset(new Ue150Camera(bus));
            break;
        case CameraModelId::E650:
        default:
            cam.reset(new E650Camera(bus));
            break;
        }
    }

    ModelView view() const
    {
        ModelView v;
        v.model = id;
        v.caps = cam->capabilities();
        v.gain_min_db = cam->gainRange().min_db;
        v.gain_max_db = cam->gainRange().max_db;
        return v;
    }
};

const CameraModelId kModels[] = {CameraModelId::E650, CameraModelId::E600, CameraModelId::He130,
                                 CameraModelId::He870, CameraModelId::Ue150};

void write_host_sample(const char *operation_id, const char *variant, const std::string &data_json)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::path("build") / "host" / "samples";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path file = dir / (std::string(operation_id) + "__" + variant + ".json");
    std::ofstream out(file, std::ios::binary);
    if (!out) {
        std::printf("FAIL sample write %s\n", file.string().c_str());
        ++g_fails;
        return;
    }
    out << "{\"ok\":true,\"data\":" << data_json << "}";
}

cJSON *parse(const std::string &json)
{
    char err[48] = {};
    cJSON *root = nullptr;
    if (!http_parse_object(json.data(), json.size(), &root, err, sizeof(err))) {
        std::printf("FAIL json parse [%s]: %s\n", json.c_str(), err);
        ++g_fails;
        return nullptr;
    }
    return root;
}

struct Written {
    bool parsed{false};
    const char *field{nullptr};
    Status status{Status::Ok};
    std::vector<std::string> frames;
    std::string data;
};

Written write_op(CameraModelId model, const char *tail, const std::string &json)
{
    Written w;
    const WriteSpec *spec = findWrite(tail);
    if (!spec) {
        std::printf("FAIL no spec for %s\n", tail);
        ++g_fails;
        return w;
    }
    Rig rig(model);
    cJSON *root = parse(json);
    if (!root) {
        return w;
    }
    Command cmd;
    const ParseResult pr = parseWrite(*spec, root, rig.view(), &cmd);
    cJSON_Delete(root);
    w.parsed = pr.ok;
    w.field = pr.field;
    if (!pr.ok) {
        w.frames = rig.stream.frames;
        return w;
    }
    w.status = applyWrite(*rig.cam, cmd);
    w.frames = rig.stream.frames;
    char data[160];
    if (renderWriteData(cmd, data, sizeof(data)) > 0) {
        w.data = data;
    }
    return w;
}

std::vector<std::string> legacy_frames(CameraModelId model, const std::function<void(CameraDeviceBase &)> &fn)
{
    Rig rig(model);
    fn(*rig.cam);
    return rig.stream.frames;
}

std::string hex2s(int v)
{
    char buf[3];
    std::snprintf(buf, sizeof(buf), "%02X", v & 0xFF);
    return buf;
}

std::string join(const std::vector<std::string> &v)
{
    std::string s;
    for (const auto &f : v) {
        s += "[" + f + "]";
    }
    return s;
}

/* ------------------------------------------------------------------------------------- */

std::string slurp(const char *path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct ContractOp {
    std::string path_tail;
    std::string method;
    std::string capability;
};

/** Операции раздела camera из api/openapi.yaml: operationId → путь, метод, x-capability. */
std::map<std::string, ContractOp> read_contract()
{
    std::map<std::string, ContractOp> ops;
    std::istringstream in(slurp("api/openapi.yaml"));
    std::string line;
    std::string path;
    std::string method;
    std::string op_id;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("  /", 0) == 0 && line.size() > 3 && line.back() == ':') {
            path = line.substr(2, line.size() - 3);
            method.clear();
            op_id.clear();
            continue;
        }
        if (line.rfind("components:", 0) == 0) {
            break;
        }
        const char *methods[] = {"get", "put", "post", "patch", "delete"};
        for (const char *m : methods) {
            if (line == std::string("    ") + m + ":") {
                method = m;
                op_id.clear();
            }
        }
        if (line.rfind("      operationId: ", 0) == 0 && path.rfind("/api/camera/", 0) == 0) {
            op_id = line.substr(19);
            ContractOp op;
            op.path_tail = path.substr(12);
            op.method = method;
            ops[op_id] = op;
        }
        if (line.rfind("      x-capability: ", 0) == 0 && !op_id.empty() && ops.count(op_id)) {
            ops[op_id].capability = line.substr(20);
        }
    }
    return ops;
}

bool flag_by_key(const CamCaps &c, const std::string &key)
{
    if (key == "synchro") return c.synchro;
    if (key == "chroma") return c.chroma;
    if (key == "paint") return c.paint;
    if (key == "hd_detail") return c.hd_detail;
    if (key == "master_detail") return c.total_dtl;
    if (key == "gamma") return c.gamma;
    if (key == "black_shade") return c.black_shade;
    if (key == "negative") return c.neg_pos;
    if (key == "scan") return c.field_frame;
    if (key == "genlock") return c.genlock;
    if (key == "agc_ceiling") return c.agc_max;
    if (key == "monitor") return c.monitor;
    if (key == "lens_interface") return c.lens_h;
    if (key == "black_balance") return c.abc;
    if (key == "menu_left_right") return c.menu_lr;
    std::printf("FAIL unknown capability key %s\n", key.c_str());
    ++g_fails;
    return false;
}

void test_table_vs_contract()
{
    size_t n = 0;
    const WriteSpec *specs = writeSpecs(&n);
    expect(n == kWriteCount && n == 28, "write table has 28 operations");
    std::set<std::string> tails;
    std::set<int> ids;
    for (size_t i = 0; i < n; ++i) {
        tails.insert(specs[i].tail);
        ids.insert(static_cast<int>(specs[i].id));
        expect(findWrite(specs[i].tail) == &specs[i], (std::string("find ") + specs[i].tail).c_str());
    }
    expect(tails.size() == n && ids.size() == n, "write table tails and ids are unique");
    expect(findWrite("nope") == nullptr && findWrite("osd/catalog") == nullptr, "unknown tail not found");

    const auto contract = read_contract();
    expect(!contract.empty(), "contract read from api/openapi.yaml");
    size_t contract_writes = 0;
    for (const auto &kv : contract) {
        const ContractOp &op = kv.second;
        const bool is_write = op.method == "put" && op.path_tail != "menu" && op.path_tail.rfind("osd/", 0) != 0;
        contract_writes += is_write ? 1 : 0;
    }
    expect(contract_writes == 28, "contract has 28 camera parameter PUTs");
    for (size_t i = 0; i < n; ++i) {
        const auto it = contract.find(specs[i].operation);
        const std::string name = std::string("contract op ") + specs[i].operation;
        expect(it != contract.end(), (name + " exists").c_str());
        if (it == contract.end()) {
            continue;
        }
        expect(it->second.path_tail == specs[i].tail && it->second.method == "put", (name + " path/method").c_str());
        const std::string want_cap = specs[i].cap_needed ? specs[i].cap_key : "";
        expect(it->second.capability == want_cap, (name + " x-capability").c_str());
        if (specs[i].cap_needed) {
            for (CameraModelId id : kModels) {
                const CamCaps caps = ccam::devices::camCapsFor(id);
                const bool want = flag_by_key(caps, specs[i].cap_key);
                expect(http_cam_cap(caps, specs[i].cap) == want,
                       (name + " cap flag " + ccam::devices::camModelKey(id)).c_str());
            }
        }
    }
    /* Остальные операции контракта: каждая отдельная, не из таблицы записей. */
    const char *others[] = {"getCameraCatalog", "readCameraValues", "getCameraModelName", "getCameraVersion",
                            "getOsdCatalog",    "getOsdSetting",    "setOsdSetting",      "setCameraMenu",
                            "pressCameraKey",   "sampleWhiteBalance", "sampleBlackBalance"};
    for (const char *id : others) {
        expect(contract.count(id) == 1, (std::string("contract has ") + id).c_str());
    }
    expect(contract.size() == 28 + sizeof(others) / sizeof(others[0]), "contract camera operation count");
    expect(contract.at("sampleBlackBalance").capability == "black_balance", "black balance x-capability");
}

void test_source_order()
{
    const std::string src = slurp("src/http_camera.cpp");
    const size_t at = src.find("esp_err_t http_camera_write(");
    expect(at != std::string::npos, "http_camera_write present");
    const char *order[] = {"http_require_caller", "bus_allowed", "http_require_cam_cap", "http_require_body",
                           "parseWrite",           "camera_up",   "run_bus",             "http_finish_ok"};
    size_t last = at;
    bool ordered = true;
    for (const char *token : order) {
        const size_t p = src.find(token, last);
        if (p == std::string::npos) {
            ordered = false;
            std::printf("FAIL order token %s\n", token);
            break;
        }
        last = p;
    }
    expect(ordered, "write handler order: caller, ota, capability, body, parse, transmitter, bus, ok");
    expect(src.find("admitMotion") == std::string::npos, "camera handlers do not admit motion");
}

/* ------------------------------------------------------------------------------------- */

void test_body_parsing()
{
    const CameraModelId e650 = CameraModelId::E650;
    for (const CameraModelId model : {e650, CameraModelId::E600, CameraModelId::He130, CameraModelId::He870,
                                      CameraModelId::Ue150}) {
        const auto caps = ccam::devices::camCapsFor(model);
        char catalog[8192];
        expect(renderCatalog(model, caps, catalog, sizeof(catalog)) > 0, "ND model catalog renders");
        cJSON *root = cJSON_Parse(catalog);
        const cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "parameters");
        const cJSON *nd = cJSON_GetObjectItemCaseSensitive(params, "nd");
        expect((nd != nullptr) == caps.synchro, "ND is listed only when enabled");
        if (nd) {
            const cJSON *choices = cJSON_GetObjectItemCaseSensitive(nd, "choices");
            const cJSON *choice = nullptr;
            expect(cJSON_GetArraySize(choices) == 4, "ND catalog has four steps");
            cJSON_ArrayForEach(choice, choices) {
                const cJSON *value = cJSON_GetObjectItemCaseSensitive(choice, "value");
                if (!cJSON_IsString(value)) {
                    expect(false, "ND choice has a string value");
                    continue;
                }
                std::string json_body = std::string("{\"step\":") + value->valuestring + "}";
                expect(write_op(model, "nd-filter", json_body.c_str()).parsed, "ND accepts advertised step");
            }
        }
        cJSON_Delete(root);
    }

    /* choices */
    Written w = write_op(e650, "shutter", "{\"choice\":\"10\"}");
    expect(w.parsed && w.data == "{\"choice\":\"10\"}", "shutter choice ok");
    expect(!write_op(e650, "shutter", "{\"choice\":\"1\"}").parsed, "E650 shutter 1/50 absent from model catalog");
    expect(write_op(CameraModelId::E600, "shutter", "{\"choice\":\"1\"}").parsed, "E600 shutter 1/50 present");
    expect(!write_op(e650, "shutter", "{\"choice\":\"99\"}").parsed, "shutter token outside catalog");
    expect(!write_op(e650, "shutter", "{\"choice\":\"\"}").parsed, "shutter empty choice");
    expect(!write_op(e650, "shutter", "{\"choice\":\"12345678901234567\"}").parsed, "shutter choice longer than 16");
    expect(!write_op(e650, "shutter", "{\"choice\":10}").parsed, "shutter choice number");
    expect(!write_op(e650, "shutter", "{\"choice\":null}").parsed, "shutter choice null");
    expect(!write_op(e650, "shutter", "{\"value\":10}").parsed, "shutter value on choice parameter");
    expect(!write_op(e650, "shutter", "{\"choice\":\"10\",\"x\":1}").parsed, "shutter unknown key");
    expect(!write_op(e650, "shutter", "{}").parsed, "shutter empty body");
    w = write_op(e650, "shutter", "{\"choice\":\"10\"}");
    expect(w.field == nullptr, "shutter ok has no field");
    w = write_op(e650, "shutter", "{\"choice\":\"77\"}");
    expect(w.field && std::strcmp(w.field, "choice") == 0, "shutter bad token names field choice");

    w = write_op(e650, "gamma", "{\"choice\":\"0a\"}");
    expect(w.parsed && w.data == "{\"choice\":\"0A\"}", "gamma hex token is canonicalised to catalog case");
    expect(write_op(e650, "gamma", "{\"choice\":\"FF\"}").parsed, "gamma FF ok");
    expect(!write_op(e650, "gamma", "{\"choice\":\"15\"}").parsed, "gamma 15 outside catalog");
    expect(write_op(CameraModelId::E600, "agc-ceiling", "{\"choice\":\"00\"}").parsed, "E600 agc ceiling Off");
    expect(!write_op(e650, "agc-ceiling", "{\"choice\":\"00\"}").parsed, "E650 agc ceiling has no Off");
    expect(write_op(CameraModelId::He870, "agc-ceiling", "{\"choice\":\"08\"}").parsed, "HE870 agc ceiling 48 dB");
    expect(!write_op(CameraModelId::E600, "agc-ceiling", "{\"choice\":\"08\"}").parsed, "E600 agc ceiling 48 dB absent");
    expect(write_op(e650, "genlock", "{\"choice\":\"1\"}").parsed, "genlock on");
    expect(!write_op(e650, "genlock", "{\"choice\":\"2\"}").parsed, "genlock 2 absent");
    expect(write_op(e650, "white-balance", "{\"choice\":\"5\"}").parsed, "E650 white balance 5600K");
    expect(!write_op(e650, "white-balance", "{\"choice\":\"1\"}").parsed, "E650 white balance 1 absent (studio set)");
    expect(write_op(CameraModelId::He130, "white-balance", "{\"choice\":\"1\"}").parsed, "HE130 white balance 1 present");
    expect(!write_op(CameraModelId::He130, "white-balance", "{\"choice\":\"6\"}").parsed, "HE130 white balance 6 absent");
    expect(!write_op(e650, "detail/master", "{\"choice\":\"80\"}").parsed, "master detail absent when capability false");

    /* hex_range */
    expect(write_op(e650, "synchro-scan", "{\"value\":1}").parsed, "synchro lower bound");
    expect(write_op(e650, "synchro-scan", "{\"value\":311}").parsed, "synchro E650 upper bound 0x137");
    expect(!write_op(e650, "synchro-scan", "{\"value\":312}").parsed, "synchro above upper bound");
    expect(!write_op(e650, "synchro-scan", "{\"value\":0}").parsed, "synchro below lower bound");
    expect(!write_op(e650, "synchro-scan", "{\"value\":-1}").parsed, "synchro negative");
    expect(!write_op(e650, "synchro-scan", "{\"value\":1.5}").parsed, "synchro fractional");
    expect(!write_op(e650, "synchro-scan", "{\"value\":\"10\"}").parsed, "synchro string value");
    expect(!write_op(e650, "synchro-scan", "{\"choice\":\"10\"}").parsed, "synchro choice on hex_range");
    expect(write_op(e650, "synchro-scan", "{\"value\":1e2}").parsed, "synchro 1e2 is an integer");
    expect(write_op(CameraModelId::He870, "synchro-scan", "{\"value\":269}").parsed, "synchro HE870 upper bound 0x10D");
    expect(!write_op(CameraModelId::He870, "synchro-scan", "{\"value\":270}").parsed, "synchro HE870 above upper bound");
    expect(!write_op(CameraModelId::He130, "synchro-scan", "{\"value\":10}").parsed, "synchro absent when capability false");

    /* gain */
    expect(write_op(e650, "gain", "{\"mode\":\"agc\"}").parsed, "gain agc");
    expect(!write_op(e650, "gain", "{\"mode\":\"agc\",\"step\":3}").parsed, "gain agc rejects step");
    expect(!write_op(e650, "gain", "{\"mode\":\"manual\"}").parsed, "gain manual needs step");
    expect(write_op(e650, "gain", "{\"mode\":\"manual\",\"step\":0}").parsed, "gain manual 0");
    expect(write_op(e650, "gain", "{\"mode\":\"manual\",\"step\":18}").parsed, "gain manual E650 max 18");
    expect(!write_op(e650, "gain", "{\"mode\":\"manual\",\"step\":19}").parsed, "gain manual above E650 range");
    expect(!write_op(e650, "gain", "{\"mode\":\"manual\",\"step\":-1}").parsed, "gain manual below E650 range");
    expect(write_op(CameraModelId::He870, "gain", "{\"mode\":\"manual\",\"step\":-6}").parsed, "gain HE870 -6");
    expect(write_op(CameraModelId::He130, "gain", "{\"mode\":\"manual\",\"step\":48}").parsed, "gain HE130 48");
    expect(!write_op(e650, "gain", "{\"mode\":\"manual\",\"step\":\"3\"}").parsed, "gain step string");
    expect(!write_op(e650, "gain", "{\"mode\":\"other\"}").parsed, "gain unknown mode");
    expect(!write_op(e650, "gain", "{\"mode\":null}").parsed, "gain mode null");

    /* iris */
    expect(write_op(e650, "iris", "{\"mode\":\"auto\"}").parsed, "iris auto");
    expect(!write_op(e650, "iris", "{\"mode\":\"auto\",\"position\":1}").parsed, "iris auto rejects position");
    expect(!write_op(e650, "iris", "{\"mode\":\"manual\"}").parsed, "iris manual needs position");
    expect(write_op(e650, "iris", "{\"mode\":\"manual\",\"position\":65535}").parsed, "iris position max");
    expect(!write_op(e650, "iris", "{\"mode\":\"manual\",\"position\":65536}").parsed, "iris position above max");
    expect(!write_op(e650, "iris", "{\"mode\":\"manual\",\"position\":-1}").parsed, "iris position negative");

    /* integer ranges */
    expect(write_op(e650, "nd-filter", "{\"step\":3}").parsed && !write_op(e650, "nd-filter", "{\"step\":4}").parsed,
           "nd step bounds 0..3");
    expect(write_op(e650, "nd-filter", "{\"step\":0}").parsed && !write_op(e650, "nd-filter", "{\"step\":-1}").parsed,
           "nd step lower bound");
    expect(write_op(e650, "chroma", "{\"level\":-3}").parsed && write_op(e650, "chroma", "{\"level\":3}").parsed &&
               !write_op(e650, "chroma", "{\"level\":4}").parsed && !write_op(e650, "chroma", "{\"level\":-4}").parsed,
           "chroma bounds -3..3");
    expect(!write_op(e650, "chroma", "{\"level\":null}").parsed, "chroma null");
    expect(write_op(e650, "paint/gain", "{\"channel\":\"red\",\"offset\":-30}").parsed &&
               write_op(e650, "paint/gain", "{\"channel\":\"blue\",\"offset\":30}").parsed &&
               !write_op(e650, "paint/gain", "{\"channel\":\"red\",\"offset\":31}").parsed,
           "paint gain bounds");
    expect(!write_op(e650, "paint/gain", "{\"channel\":\"master\",\"offset\":0}").parsed, "paint gain has no master");
    expect(write_op(e650, "paint/pedestal", "{\"channel\":\"master\",\"offset\":0}").parsed, "paint pedestal master");
    expect(!write_op(e650, "paint/pedestal", "{\"channel\":\"green\",\"offset\":0}").parsed, "paint pedestal bad channel");
    expect(!write_op(e650, "paint/pedestal", "{\"offset\":0}").parsed, "paint pedestal needs channel");
    expect(write_op(e650, "detail", "{\"level\":2}").parsed && !write_op(e650, "detail", "{\"level\":3}").parsed,
           "detail bounds 0..2");
    expect(!write_op(e650, "detail", "{\"level\":10}").parsed, "detail 10 rejected before bus");
    expect(write_op(CameraModelId::He870, "detail/hd", "{\"level\":0}").parsed, "hd detail");
    expect(write_op(e650, "noise-reduction", "{\"level\":2}").parsed && !write_op(e650, "noise-reduction", "{\"level\":3}").parsed,
           "noise reduction bounds 0..2");
    expect(write_op(e650, "digital-gain", "{\"level\":5}").parsed && !write_op(e650, "digital-gain", "{\"level\":6}").parsed,
           "digital gain bounds 0..5");
    expect(write_op(e650, "metering/area", "{\"index\":7}").parsed && !write_op(e650, "metering/area", "{\"index\":2}").parsed,
           "metering area catalog indices");
    expect(write_op(e650, "metering/peak", "{\"balance\":0}").parsed && write_op(e650, "metering/peak", "{\"balance\":100}").parsed &&
               !write_op(e650, "metering/peak", "{\"balance\":101}").parsed,
           "metering peak bounds 0..100");
    expect(write_op(e650, "scene", "{\"file\":3}").parsed && !write_op(e650, "scene", "{\"file\":4}").parsed &&
               !write_op(e650, "scene", "{\"file\":-1}").parsed,
           "scene file bounds 0..3");

    /* enums and booleans */
    expect(write_op(e650, "bars", "{\"mode\":\"bars\"}").parsed && write_op(e650, "bars", "{\"mode\":\"picture\"}").parsed &&
               !write_op(e650, "bars", "{\"mode\":\"camera\"}").parsed,
           "bars modes");
    expect(write_op(e650, "scan", "{\"mode\":\"frame_2\"}").parsed && !write_op(e650, "scan", "{\"mode\":\"frame2\"}").parsed,
           "scan modes");
    expect(write_op(e650, "polarity", "{\"negative\":true}").parsed && !write_op(e650, "polarity", "{\"negative\":1}").parsed &&
               !write_op(e650, "polarity", "{\"negative\":null}").parsed,
           "polarity boolean only");
    expect(write_op(e650, "shading", "{\"enabled\":false}").parsed && !write_op(e650, "shading", "{\"enabled\":\"no\"}").parsed,
           "shading boolean only");
    expect(write_op(e650, "focus", "{\"automatic\":true}").parsed && !write_op(e650, "focus", "{\"auto\":true}").parsed,
           "focus mode key");

    /* tokens */
    expect(write_op(e650, "scene/memory", "{\"token\":\"A1\"}").parsed && write_op(e650, "scene/memory", "{\"token\":\"12345678\"}").parsed,
           "scene memory token");
    expect(!write_op(e650, "scene/memory", "{\"token\":\"123456789\"}").parsed && !write_op(e650, "scene/memory", "{\"token\":\"\"}").parsed &&
               !write_op(e650, "scene/memory", "{\"token\":\"a-b\"}").parsed,
           "scene memory token shape");
    expect(write_op(e650, "monitor", "{\"page\":\"0a\",\"value\":\"5\"}").parsed &&
               write_op(e650, "monitor", "{\"page\":\"FF\",\"value\":\"1f\"}").parsed,
           "monitor page and value");
    expect(!write_op(e650, "monitor", "{\"page\":\"0\",\"value\":\"5\"}").parsed &&
               !write_op(e650, "monitor", "{\"page\":\"00\",\"value\":\"123\"}").parsed &&
               !write_op(e650, "monitor", "{\"page\":\"0G\",\"value\":\"1\"}").parsed,
           "monitor bad shapes");
    expect(write_op(e650, "lens-interface", "{\"code\":\"1f\"}").parsed && !write_op(e650, "lens-interface", "{\"code\":\"1\"}").parsed,
           "lens interface code");

    /* every operation rejects a non-object body and an unknown key */
    size_t n = 0;
    const WriteSpec *specs = writeSpecs(&n);
    for (size_t i = 0; i < n; ++i) {
        Rig rig(CameraModelId::E650);
        cJSON *arr = cJSON_CreateArray();
        Command cmd;
        expect(!parseWrite(specs[i], arr, rig.view(), &cmd).ok, (std::string("non-object body ") + specs[i].tail).c_str());
        cJSON_Delete(arr);
        cJSON *root = parse("{\"zzz\":1}");
        expect(!parseWrite(specs[i], root, rig.view(), &cmd).ok, (std::string("unknown key ") + specs[i].tail).c_str());
        cJSON_Delete(root);
    }
}

/* ------------------------------------------------------------------------------------- */

struct WireCase {
    CameraModelId model;
    const char *tail;
    const char *body;
    std::vector<std::string> frames;
    const char *data;
    std::function<void(CameraDeviceBase &)> legacy; ///< те же вызовы драйвера, что у on_cam
};

void test_wire_conversion()
{
    using namespace ccam::devices;
    const std::string osd_gamma = "OSD:" + hex2s(ccam::catalog::subcode(ccam::catalog::OsdItem::Gamma)) + ":0A";
    const std::string osd_agc = "OSD:" + hex2s(ccam::catalog::subcode(ccam::catalog::OsdItem::AgcMax)) + ":02";
    const std::string osa_gen = "OSA:" + hex2s(ccam::catalog::subcode(ccam::catalog::VideoMenuItem::GenlockInput)) + ":1";
    const std::string osa_shade =
        "OSA:" + hex2s(ccam::catalog::subcode(ccam::catalog::VideoMenuItem::BlackShadingCorrectDig)) + ":1";

    const std::vector<WireCase> cases = {
        {CameraModelId::E650, "shutter", "{\"choice\":\"10\"}", {"OSH:A"}, "{\"choice\":\"10\"}",
         [](CameraDeviceBase &c) { c.setShutterMode(10); }},
        {CameraModelId::E650, "shutter", "{\"choice\":\"0\"}", {"OSH:0"}, "{\"choice\":\"0\"}",
         [](CameraDeviceBase &c) { c.setShutterMode(0); }},
        {CameraModelId::E650, "synchro-scan", "{\"value\":160}", {"OMS:0A0"}, "{\"value\":160}",
         [](CameraDeviceBase &c) { c.setSynchroScan("0A0"); }},
        {CameraModelId::E650, "synchro-scan", "{\"value\":1}", {"OMS:001"}, "{\"value\":1}",
         [](CameraDeviceBase &c) { c.setSynchroScan("001"); }},
        {CameraModelId::E650, "gain", "{\"mode\":\"agc\"}", {"OGU:80"}, "{\"mode\":\"agc\"}",
         [](CameraDeviceBase &c) { c.setAGC(); }},
        {CameraModelId::E650, "gain", "{\"mode\":\"manual\",\"step\":5}", {"OGU:0D"}, "{\"mode\":\"manual\",\"step\":5}",
         [](CameraDeviceBase &c) { c.setGain(5); }},
        {CameraModelId::He870, "gain", "{\"mode\":\"manual\",\"step\":-6}", {"OGU:02"}, "{\"mode\":\"manual\",\"step\":-6}",
         [](CameraDeviceBase &c) { c.setGain(-6); }},
        {CameraModelId::He130, "gain", "{\"mode\":\"manual\",\"step\":48}", {"OGU:38"}, "{\"mode\":\"manual\",\"step\":48}",
         [](CameraDeviceBase &c) { c.setGain(48); }},
        {CameraModelId::E650, "iris", "{\"mode\":\"auto\"}", {"ORS:1"}, "{\"mode\":\"auto\"}",
         [](CameraDeviceBase &c) { c.setIrisAutoManual(ccam::IrisAutoManual::Auto); }},
        {CameraModelId::E650, "iris", "{\"mode\":\"manual\",\"position\":32768}", {"ORS:0", "ORV:1FF"},
         "{\"mode\":\"manual\",\"position\":32768}",
         [](CameraDeviceBase &c) {
             c.setIrisAutoManual(ccam::IrisAutoManual::Manual);
             c.setManualIris(32768);
         }},
        {CameraModelId::E650, "nd-filter", "{\"step\":3}", {"OFT:3"}, "{\"step\":3}",
         [](CameraDeviceBase &c) { c.setFilter(3); }},
        {CameraModelId::E650, "white-balance", "{\"choice\":\"2\"}", {"OAW:1"}, "{\"choice\":\"2\"}",
         [](CameraDeviceBase &c) { c.setAwcMode(2); }},
        {CameraModelId::E650, "white-balance", "{\"choice\":\"5\"}", {"OAW:5"}, "{\"choice\":\"5\"}",
         [](CameraDeviceBase &c) { c.setAwcMode(5); }},
        {CameraModelId::He130, "white-balance", "{\"choice\":\"5\"}", {"OAW:5"}, "{\"choice\":\"5\"}",
         [](CameraDeviceBase &c) { c.setAwcMode(5); }},
        {CameraModelId::E650, "chroma", "{\"level\":-3}", {"OCG:00"}, "{\"level\":-3}",
         [](CameraDeviceBase &c) { c.setChromaLevel(static_cast<ccam::Levels>(0)); }},
        {CameraModelId::E650, "chroma", "{\"level\":0}", {"OCG:03"}, "{\"level\":0}",
         [](CameraDeviceBase &c) { c.setChromaLevel(static_cast<ccam::Levels>(3)); }},
        {CameraModelId::E650, "chroma", "{\"level\":3}", {"OCG:06"}, "{\"level\":3}",
         [](CameraDeviceBase &c) { c.setChromaLevel(static_cast<ccam::Levels>(6)); }},
        {CameraModelId::E650, "paint/gain", "{\"channel\":\"red\",\"offset\":-30}", {"ORG:00"},
         "{\"channel\":\"red\",\"offset\":-30}", [](CameraDeviceBase &c) { c.setRGain("00"); }},
        {CameraModelId::E650, "paint/gain", "{\"channel\":\"blue\",\"offset\":30}", {"OBG:3C"},
         "{\"channel\":\"blue\",\"offset\":30}", [](CameraDeviceBase &c) { c.setBGain("3C"); }},
        {CameraModelId::E650, "paint/pedestal", "{\"channel\":\"red\",\"offset\":0}", {"ORD:1E"},
         "{\"channel\":\"red\",\"offset\":0}", [](CameraDeviceBase &c) { c.setRPedestal("1E"); }},
        {CameraModelId::E650, "paint/pedestal", "{\"channel\":\"blue\",\"offset\":1}", {"OBD:1F"},
         "{\"channel\":\"blue\",\"offset\":1}", [](CameraDeviceBase &c) { c.setBPedestal("1F"); }},
        {CameraModelId::E650, "paint/pedestal", "{\"channel\":\"master\",\"offset\":-1}", {"OTD:1D"},
         "{\"channel\":\"master\",\"offset\":-1}", [](CameraDeviceBase &c) { c.setTPedestal("1D"); }},
        {CameraModelId::E650, "detail", "{\"level\":2}", {"ODT:2"}, "{\"level\":2}",
         [](CameraDeviceBase &c) { c.setDetail(2); }},
        {CameraModelId::He870, "detail/hd", "{\"level\":2}", {"OHD:2"}, "{\"level\":2}",
         [](CameraDeviceBase &c) { c.setHdDetail(2); }},
        {CameraModelId::E650, "gamma", "{\"choice\":\"0a\"}", {osd_gamma}, "{\"choice\":\"0A\"}",
         [](CameraDeviceBase &c) { c.setGamma("0A"); }},
        {CameraModelId::E650, "noise-reduction", "{\"level\":2}", {"ODD:2"}, "{\"level\":2}",
         [](CameraDeviceBase &c) { c.setDnr3d(2); }},
        {CameraModelId::E650, "shading", "{\"enabled\":true}", {osa_shade}, "{\"enabled\":true}",
         [](CameraDeviceBase &c) { c.setBlackShadingCorrect(true); }},
        {CameraModelId::E650, "bars", "{\"mode\":\"bars\"}", {"DCB:1"}, "{\"mode\":\"bars\"}",
         [](CameraDeviceBase &c) { c.setColorBar(ccam::ColorBarMode::ColorBar); }},
        {CameraModelId::E650, "bars", "{\"mode\":\"picture\"}", {"DCB:0"}, "{\"mode\":\"picture\"}",
         [](CameraDeviceBase &c) { c.setColorBar(ccam::ColorBarMode::Camera); }},
        {CameraModelId::E650, "polarity", "{\"negative\":true}", {"ONP:1"}, "{\"negative\":true}",
         [](CameraDeviceBase &c) { c.setNegPos(true); }},
        {CameraModelId::E650, "polarity", "{\"negative\":false}", {"ONP:0"}, "{\"negative\":false}",
         [](CameraDeviceBase &c) { c.setNegPos(false); }},
        {CameraModelId::E650, "scan", "{\"mode\":\"frame_2\"}", {"OFR:2"}, "{\"mode\":\"frame_2\"}",
         [](CameraDeviceBase &c) { c.setFieldFrame(ccam::FieldFrameMode::Frame2); }},
        {CameraModelId::E650, "digital-gain", "{\"level\":5}", {"ODG:5"}, "{\"level\":5}",
         [](CameraDeviceBase &c) { c.setDigitalGainUp(5); }},
        {CameraModelId::E650, "metering/area", "{\"index\":5}", {"ORA:5"}, "{\"index\":5}",
         [](CameraDeviceBase &c) { c.setLightArea(5); }},
        {CameraModelId::E650, "metering/peak", "{\"balance\":50}", {"OPV:32"}, "{\"balance\":50}",
         [](CameraDeviceBase &c) { c.setLightPeakAvg("32"); }},
        {CameraModelId::E650, "metering/peak", "{\"balance\":100}", {"OPV:64"}, "{\"balance\":100}",
         [](CameraDeviceBase &c) { c.setLightPeakAvg("64"); }},
        {CameraModelId::E650, "metering/peak", "{\"balance\":0}", {"OPV:00"}, "{\"balance\":0}",
         [](CameraDeviceBase &c) { c.setLightPeakAvg("00"); }},
        {CameraModelId::E650, "scene", "{\"file\":2}", {"XSF:3"}, "{\"file\":2}",
         [](CameraDeviceBase &c) { c.setSceneFile(2); }},
        {CameraModelId::Ue150, "scene", "{\"file\":0}", {"XSF:1"}, "{\"file\":0}",
         [](CameraDeviceBase &c) { c.setSceneFile(0); }},
        {CameraModelId::E650, "scene/memory", "{\"token\":\"A1\"}", {"XSF:A1"}, "{\"token\":\"A1\"}",
         [](CameraDeviceBase &c) { c.selectScene("A1"); }},
        {CameraModelId::E650, "genlock", "{\"choice\":\"1\"}", {osa_gen}, "{\"choice\":\"1\"}",
         [](CameraDeviceBase &c) { c.setGenlockInput("1"); }},
        {CameraModelId::E650, "agc-ceiling", "{\"choice\":\"02\"}", {osd_agc}, "{\"choice\":\"02\"}",
         [](CameraDeviceBase &c) { c.setAgcMax("02"); }},
        {CameraModelId::E650, "monitor", "{\"page\":\"0a\",\"value\":\"5\"}", {"D0A:5"}, "{\"page\":\"0A\",\"value\":\"5\"}",
         [](CameraDeviceBase &c) { c.setMonitor("0A", "5"); }},
        {CameraModelId::E650, "lens-interface", "{\"code\":\"1f\"}", {"H1F"}, "{\"code\":\"1F\"}",
         [](CameraDeviceBase &c) { c.lensContact("1F"); }},
        {CameraModelId::E650, "focus", "{\"automatic\":true}", {"OAF:1"}, "{\"automatic\":true}",
         [](CameraDeviceBase &c) { c.setAutoFocus(ccam::Switch::On); }},
    };

    std::set<std::string> covered;
    for (const WireCase &c : cases) {
        const std::string label = std::string(ccam::devices::camModelKey(c.model)) + " " + c.tail + " " + c.body;
        const Written w = write_op(c.model, c.tail, c.body);
        expect(w.parsed, (label + " parsed").c_str());
        expect(w.status == Status::Ok, (label + " status ok").c_str());
        expect_str(join(w.frames), join(c.frames), label + " wire");
        expect_str(join(w.frames), join(legacy_frames(c.model, c.legacy)), label + " equals legacy call");
        expect_str(w.data, c.data, label + " echo");
        covered.insert(c.tail);
    }
    /* master detail не доступен ни одной модели: проверяется отдельно, капабилити false */
    size_t n = 0;
    const WriteSpec *specs = writeSpecs(&n);
    for (size_t i = 0; i < n; ++i) {
        if (!covered.count(specs[i].tail) && std::strcmp(specs[i].tail, "detail/master") != 0) {
            std::printf("FAIL wire case missing for %s\n", specs[i].tail);
            ++g_fails;
        }
    }
    expect(!covered.count("detail/master"), "detail/master has no wire case (capability false on every model)");

    /* значения вне каталога отсекаются до шины */
    Written w = write_op(CameraModelId::E650, "detail", "{\"level\":10}");
    expect(!w.parsed, "detail level 10: parse rejects before bus");
    w = write_op(CameraModelId::E650, "nd-filter", "{\"step\":8}");
    expect(!w.parsed, "nd step 8 rejected before bus");
    w = write_op(CameraModelId::E650, "nd-filter", "{\"step\":12}");
    expect(!w.parsed, "nd step 12 rejected before bus");
    w = write_op(CameraModelId::E650, "metering/area", "{\"index\":200}");
    expect(!w.parsed, "metering area 200 rejected before bus");

    /* камера молчит: Timeout, а не device_rejected */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.all_silent = true;
        cJSON *root = parse("{\"level\":2}");
        Command cmd;
        const WriteSpec *spec = findWrite("detail");
        const bool ok = parseWrite(*spec, root, rig.view(), &cmd).ok;
        cJSON_Delete(root);
        expect(ok && applyWrite(*rig.cam, cmd) == Status::Timeout, "silent camera is device_timeout");
    }
    /* iris manual: если ORS отказал, ORV не уходит */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.silent.insert("ORS");
        cJSON *root = parse("{\"mode\":\"manual\",\"position\":100}");
        Command cmd;
        const bool ok = parseWrite(*findWrite("iris"), root, rig.view(), &cmd).ok;
        cJSON_Delete(root);
        expect(ok && applyWrite(*rig.cam, cmd) == Status::Timeout && rig.stream.frames.size() == 1,
               "iris manual stops after ORS timeout");
    }
    /* write echo: второй set только после эха первого (задержка эха как на железе). */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.write_echo_delay = 8;
        cJSON *root = parse("{\"mode\":\"manual\",\"position\":32768}");
        Command cmd;
        const bool ok = parseWrite(*findWrite("iris"), root, rig.view(), &cmd).ok;
        cJSON_Delete(root);
        expect(ok && applyWrite(*rig.cam, cmd) == Status::Ok && rig.stream.frames.size() == 2 &&
                   rig.stream.frames[0] == "ORS:0" && rig.stream.frames[1] == "ORV:1FF",
               "iris manual waits for ORS echo before ORV");
    }
    {
        Rig rig(CameraModelId::E650);
        rig.stream.answers["ORS"] = "ER1:ORS";
        expect(rig.cam->setIrisAutoManual(ccam::IrisAutoManual::Auto) == Status::Nack, "write ER1 echo is nack");
    }
}

/* ------------------------------------------------------------------------------------- */

void test_camera_exchange_integrity()
{
    Rig rig(CameraModelId::E650);
    uint8_t mode = 99;
    rig.stream.scripted_reply = {"\x06\x02" "OAW:2" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Ok && mode == 2,
           "coalesced ACK and answer are retained");
    expect(!rig.lock.nested && rig.lock.depth == 0 && rig.lock.acquisitions == 1,
           "camera exchange acquires transport lock once without recursion");

    rig.stream.scripted_reply = {"\x06", "\x06\x02" "OA", "W:2", "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Ok && mode == 2,
           "fragmented answer with duplicate ACK");

    rig.stream.scripted_reply = {"\x02" "ORS:1" "\x03\x06\x02" "OAW:2" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Ok && mode == 2,
           "delayed frame before ACK cannot satisfy the new query");

    rig.stream.scripted_reply = {"\x06\x02" "ORS:1" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Io && mode == 2,
           "foreign reply cannot replace typed value");
    rig.stream.scripted_reply = {"\x06\x02" "OAW:2"};
    expect(rig.cam->requestAwcMode(mode) == Status::Timeout,
           "incomplete frame times out");
    rig.stream.scripted_reply = {"\x06\x02" "OAW:" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Io,
           "missing data is rejected");
    rig.stream.scripted_reply = {"\x06\x02" "OAW:2" "\x01\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Io,
           "control bytes in payload are rejected");

    rig.stream.scripted_reply = {"\x02" "ER1:QAW" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Nack, "documented ER before ACK is a refusal");
    rig.stream.scripted_reply = {"\x06\x02" "ER2:QAW" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Nack, "documented ER after ACK is a refusal");
    rig.stream.scripted_reply = {"\x06\x02" "ER3:OAW" "\x03"};
    expect(rig.cam->sendRaw("OAW", "2") == Status::Nack, "documented write refusal");
    rig.stream.scripted_reply = {"\x06\x02" "ER9:QAW" "\x03"};
    expect(rig.cam->requestAwcMode(mode) == Status::Io, "undocumented ER is invalid");
    rig.stream.scripted_reply = {"\x06\x02" "OAW:2" "\x03"};
    expect(rig.cam->sendRaw("OAW", "2") == Status::Ok, "coalesced write ACK and echo");

    rig.stream.scripted_reply = {"\x06\x02" "OAW:1" "\x03"};
    expect(rig.cam->sendRaw("OAW", "2") == Status::Timeout,
           "different echo cannot confirm a camera write");
    rig.stream.scripted_reply = {"\x06" + std::string("\x02") + std::string(64, 'X')};
    expect(rig.cam->requestAwcMode(mode) == Status::Buffer,
           "oversized UART frame reports buffer error");

    char exact[8] = {};
    expect(rig.cam->requestModel(exact, sizeof(exact)) == Status::Ok &&
               std::strcmp(exact, "AW-E650") == 0,
           "model value and NUL fit exactly");
    char short_text[7] = "old";
    expect(rig.cam->requestModel(short_text, sizeof(short_text)) == Status::Buffer && short_text[0] == '\0',
           "model value cannot be silently truncated");
    char short_payload[11] = "old";
    expect(rig.cam->requestRaw("QID", short_payload, sizeof(short_payload)) == Status::Buffer &&
               short_payload[0] == '\0',
           "framed response payload cannot be silently truncated");
}

void test_menu_keys_and_samples()
{
    bool open = false;
    cJSON *root = parse("{\"open\":true}");
    expect(parseMenuOpen(root, &open) && open, "menu open true");
    cJSON_Delete(root);
    root = parse("{\"open\":1}");
    expect(!parseMenuOpen(root, &open), "menu open number");
    cJSON_Delete(root);
    root = parse("{\"open\":true,\"x\":1}");
    expect(!parseMenuOpen(root, &open), "menu open unknown key");
    cJSON_Delete(root);

    const char *names[] = {"enter", "item", "yes", "no", "left", "right"};
    const char *wire[] = {"DIT:1", "DIT:1", "DUP:1", "DDW:1", "DLT:1", "DRT:1"};
    for (int i = 0; i < 6; ++i) {
        MenuKeyId key{};
        const std::string body = std::string("{\"key\":\"") + names[i] + "\"}";
        root = parse(body);
        expect(parseMenuKey(root, &key), (std::string("menu key ") + names[i]).c_str());
        cJSON_Delete(root);
        expect(menuKeyNeedsLeftRight(key) == (i >= 4), (std::string("menu key capability ") + names[i]).c_str());
        Rig rig(CameraModelId::He130);
        expect(pressMenuKey(*rig.cam, key) == Status::Ok && rig.stream.frames.size() == 1 && rig.stream.frames[0] == wire[i],
               (std::string("menu key wire on HE130 ") + names[i]).c_str());
        if (i >= 4) {
            Rig other(CameraModelId::E650);
            expect(pressMenuKey(*other.cam, key) == Status::Param && other.stream.frames.empty(),
                   (std::string("left/right on E650 sends nothing ") + names[i]).c_str());
        }
    }
    root = parse("{\"key\":\"menu\"}");
    MenuKeyId key{};
    expect(!parseMenuKey(root, &key), "menu key unknown name");
    cJSON_Delete(root);
    root = parse("{\"key\":null}");
    expect(!parseMenuKey(root, &key), "menu key null");
    cJSON_Delete(root);

    {
        Rig rig(CameraModelId::E650);
        expect(rig.cam->setMenuOnOff(ccam::Switch::On) == Status::Ok && rig.stream.frames.back() == "DUS:1", "menu open wire");
        expect(rig.cam->awcStart() == Status::Ok && rig.stream.frames.back() == "OWS", "white balance sample wire");
        expect(rig.cam->abcBalanceStart() == Status::Ok && rig.stream.frames.back() == "OAS", "black balance sample wire");
    }
    /* delivery: ACK действительно проверяется. Нет ACK — Timeout, а не «transmitted». */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.silent.insert("DIT");
        MenuKeyId item = MenuKeyId::Item;
        expect(pressMenuKey(*rig.cam, item) == Status::Timeout, "menu key without ACK is a timeout (delivery is acknowledged)");
    }

    /* identity и OSD через ccam */
    {
        Rig rig(CameraModelId::E650);
        char text[24] = {};
        expect(rig.cam->requestModel(text, sizeof(text)) == Status::Ok && std::strcmp(text, "AW-E650") == 0, "identity model");
        expect(rig.cam->requestSoftwareVersion(text, sizeof(text)) == Status::Ok && std::strcmp(text, "1.23") == 0, "identity version");
        char token[17] = {};
        expect(readOsdToken(*rig.cam, "gamma", token) == Status::Ok && std::strcmp(token, "01") == 0, "osd read token");
        expect(osdTokenValid("gamma", CameraModelId::E650, "0a", token) && std::strcmp(token, "0A") == 0, "osd token canonical");
        expect(!osdTokenValid("gamma", CameraModelId::E650, "99", token), "osd token outside catalog");
        expect(!osdTokenValid("wclip", CameraModelId::E650, "10", token), "osd linear above max");
        expect(osdTokenValid("wclip", CameraModelId::E650, "0F", token), "osd linear at max");
        expect(!osdTokenValid("nope", CameraModelId::E650, "00", token), "osd unknown name");
        rig.stream.frames.clear();
        const std::string gamma_frame = "OSD:" + hex2s(ccam::catalog::subcode(ccam::catalog::OsdItem::Gamma)) + ":0A";
        expect(ccam::devices::setOsdParam(*rig.cam, "gamma", "0A") == Status::Ok && rig.stream.frames.size() == 1 &&
                   rig.stream.frames[0] == gamma_frame,
               "osd write frame");
        /* KNEE: query code FF (Dynamic) goes out as 00, as in legacy */
        rig.stream.frames.clear();
        expect(ccam::devices::setOsdParam(*rig.cam, "knee", "FF") == Status::Ok &&
                   rig.stream.frames[0] ==
                       "OSD:" + hex2s(ccam::catalog::subcode(ccam::catalog::OsdItem::KneePoint)) + ":00",
               "osd knee Dynamic control code");
        /* E650 live: неподдерживаемый OSD → ER1:OSD, не значение «OSD». */
        rig.stream.answers.clear();
        rig.stream.answers["QSD:0B"] = "ER1:OSD";
        char raw[40] = {};
        expect(rig.cam->requestOsd(ccam::catalog::OsdItem::HdHDtlLevelH, raw, sizeof(raw)) == Status::Nack,
               "osd ER1 OSD echo");
        expect(readOsdToken(*rig.cam, "hd_hdtl_h", token) == Status::Nack, "readOsdToken ER1 OSD echo");
        rig.stream.answers["QSD:00"] = "OSD:00:00";
        expect(readOsdToken(*rig.cam, "gamma", token) == Status::Ok && std::strcmp(token, "00") == 0,
               "osd good OSD:00:00");
        rig.stream.answers["QSA:" + hex2s(ccam::catalog::subcode(ccam::catalog::VideoMenuItem::GenlockInput))] =
            "ER1:QSA";
        expect(rig.cam->requestVideoMenu(ccam::catalog::VideoMenuItem::GenlockInput, raw, sizeof(raw)) == Status::Nack,
               "genlock ER1 QSA echo");
        rig.stream.answers["QSA:" + hex2s(ccam::catalog::subcode(ccam::catalog::VideoMenuItem::GenlockInput))] =
            "OSA:A0:1";
        expect(rig.cam->requestVideoMenu(ccam::catalog::VideoMenuItem::GenlockInput, raw, sizeof(raw)) == Status::Ok &&
                   std::strcmp(raw, "OSA:A0:1") == 0,
               "genlock OSA:A0:1");
    }
    char tok[17];
    root = parse("{\"value\":\"0A\"}");
    expect(parseOsdWrite(root, tok) && std::strcmp(tok, "0A") == 0, "osd body ok");
    cJSON_Delete(root);
    root = parse("{\"value\":\"\"}");
    expect(!parseOsdWrite(root, tok), "osd body empty");
    cJSON_Delete(root);
    root = parse("{\"value\":10}");
    expect(!parseOsdWrite(root, tok), "osd body number");
    cJSON_Delete(root);
    root = parse("{\"value\":\"0A\",\"x\":1}");
    expect(!parseOsdWrite(root, tok), "osd body unknown key");
    cJSON_Delete(root);
    root = parse("{\"value\":\"12345678901234567\"}");
    expect(!parseOsdWrite(root, tok), "osd body longer than 16");
    cJSON_Delete(root);
}

/* ------------------------------------------------------------------------------------- */

const cJSON *member(const cJSON *obj, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}

bool is_name(const char *s)
{
    if (!s || s[0] < 'a' || s[0] > 'z') {
        return false;
    }
    size_t n = 1;
    for (; s[n]; ++n) {
        const char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return n <= 32;
}

/** Структура CameraCatalog из контракта: keys, kind, choices/hex_range, dependencies. */
bool catalog_valid(const cJSON *root, CameraModelId model, const CamCaps &caps, std::string *why)
{
    auto fail = [&](const std::string &m) {
        *why = m;
        return false;
    };
    if (!cJSON_IsObject(root)) {
        return fail("not object");
    }
    const char *top[] = {"camera", "parameters", "dependencies", nullptr};
    if (http_reject_unknown(root, top)) {
        return fail("top keys");
    }
    const cJSON *cam = member(root, "camera");
    if (!cJSON_IsString(cam) || std::strcmp(cam->valuestring, ccam::devices::camModelKey(model)) != 0) {
        return fail("camera key");
    }
    const cJSON *params = member(root, "parameters");
    if (!cJSON_IsObject(params)) {
        return fail("parameters");
    }
    const char *allowed[] = {"white_balance", "scene", "shutter", "synchro", "gamma", "agc_ceiling", "master_detail",
                             "genlock", "bars", "detail", "hd_detail", "nd", "metering_area", nullptr};
    if (http_reject_unknown(params, allowed)) {
        return fail("parameter names");
    }
    for (const cJSON *p = params->child; p; p = p->next) {
        const cJSON *kind = member(p, "kind");
        if (!cJSON_IsString(kind)) {
            return fail("kind");
        }
        if (std::strcmp(kind->valuestring, "choices") == 0) {
            const char *keys[] = {"kind", "choices", nullptr};
            const cJSON *choices = member(p, "choices");
            if (http_reject_unknown(p, keys) || !cJSON_IsArray(choices) || cJSON_GetArraySize(choices) < 1) {
                return fail(std::string("choices shape ") + p->string);
            }
            std::set<std::string> seen;
            for (const cJSON *c = choices->child; c; c = c->next) {
                const char *ck[] = {"value", "label", nullptr};
                const cJSON *v = member(c, "value");
                const cJSON *l = member(c, "label");
                if (http_reject_unknown(c, ck) || !cJSON_IsString(v) || !cJSON_IsString(l) || v->valuestring[0] == '\0' ||
                    std::strlen(v->valuestring) > 16 || !seen.insert(v->valuestring).second) {
                    return fail(std::string("choice item ") + p->string);
                }
            }
        } else if (std::strcmp(kind->valuestring, "hex_range") == 0) {
            const char *keys[] = {"kind", "minimum", "maximum", "digits", nullptr};
            const cJSON *lo = member(p, "minimum");
            const cJSON *hi = member(p, "maximum");
            const cJSON *dg = member(p, "digits");
            if (http_reject_unknown(p, keys) || !cJSON_IsNumber(lo) || !cJSON_IsNumber(hi) || !cJSON_IsNumber(dg) ||
                lo->valueint < 0 || lo->valueint > hi->valueint || dg->valueint < 1 || dg->valueint > 8) {
                return fail(std::string("hex_range shape ") + p->string);
            }
        } else {
            return fail("unknown kind");
        }
    }
    /* Ключи присутствуют ровно там, где capability позволяет */
    const struct {
        const char *name;
        bool want;
    } expect_keys[] = {
        {"white_balance", true}, {"scene", true},        {"shutter", true},       {"synchro", caps.synchro},
        {"gamma", caps.gamma},   {"agc_ceiling", caps.agc_max}, {"master_detail", caps.total_dtl},
        {"genlock", caps.genlock}, {"bars", true},       {"detail", true}, {"nd", caps.synchro},
        {"metering_area", true}, {"hd_detail", caps.hd_detail},
    };
    for (const auto &k : expect_keys) {
        if ((member(params, k.name) != nullptr) != k.want) {
            return fail(std::string("presence of ") + k.name);
        }
    }
    const cJSON *deps = member(root, "dependencies");
    if (!cJSON_IsArray(deps)) {
        return fail("dependencies");
    }
    std::set<std::string> names;
    for (const cJSON *d = deps->child; d; d = d->next) {
        const char *dk[] = {"name", "gate", nullptr};
        const cJSON *nm = member(d, "name");
        const cJSON *gt = member(d, "gate");
        if (http_reject_unknown(d, dk) || !cJSON_IsString(nm) || !cJSON_IsString(gt) || !names.insert(nm->valuestring).second) {
            return fail("dependency item");
        }
    }
    return true;
}

void test_catalogs()
{
    size_t max_catalog = 0;
    for (CameraModelId id : kModels) {
        const CamCaps caps = ccam::devices::camCapsFor(id);
        const std::string label = ccam::devices::camModelKey(id);
        char buf[kCatalogBuf];
        const size_t n = renderCatalog(id, caps, buf, sizeof(buf));
        expect(n > 0 && n == std::strlen(buf), (label + " catalog renders").c_str());
        max_catalog = n > max_catalog ? n : max_catalog;
        cJSON *root = parse(buf);
        std::string why;
        const bool ok = root && catalog_valid(root, id, caps, &why);
        if (!ok) {
            std::printf("catalog %s: %s\n", label.c_str(), why.c_str());
        }
        expect(ok, (label + " catalog structure").c_str());
        if (ok) {
            write_host_sample("getCameraCatalog", label.c_str(), std::string(buf, n));
        }
        if (root) {
            /* deps не вылетают за каталог: каждое имя — имя образца, чей gate известен */
            const cJSON *deps = member(root, "dependencies");
            size_t expect_deps = 0;
            size_t n_poll = 0;
            const auto *deps_tab = ccam::devices::camMenuDeps(n_poll);
            for (size_t i = 0; i < n_poll; ++i) {
                expect_deps += ccam::devices::camMenuCapOk(deps_tab[i].cap, caps) ? 1 : 0;
            }
            expect(static_cast<size_t>(cJSON_GetArraySize(deps)) == expect_deps, (label + " catalog dependency count").c_str());
        }
        cJSON_Delete(root);
        char tiny[40];
        expect(renderCatalog(id, caps, tiny, sizeof(tiny)) == 0, (label + " catalog small buffer reports overflow").c_str());
    }
    std::printf("INFO catalog max %zu bytes of %zu\n", max_catalog, kCatalogBuf);
    expect(max_catalog + 512 < kCatalogBuf, "catalog buffer has headroom");

    /* OSD */
    const size_t count = osdItemCount();
    expect(count >= 50, "osd catalog item count");
    std::set<std::string> names;
    size_t max_item = 0;
    bool all_ok = true;
    for (CameraModelId id : kModels) {
        for (size_t i = 0; i < count; ++i) {
            char buf[kOsdItemBuf];
            const size_t n = renderOsdItem(id, i, buf, sizeof(buf));
            max_item = n > max_item ? n : max_item;
            cJSON *item = n ? parse(buf) : nullptr;
            bool ok = item != nullptr;
            if (ok) {
                const cJSON *name = member(item, "name");
                const cJSON *kind = member(item, "kind");
                ok = cJSON_IsString(name) && is_name(name->valuestring) && cJSON_IsString(kind) &&
                     cJSON_IsString(member(item, "group")) && cJSON_IsString(member(item, "title"));
                if (ok && std::strcmp(kind->valuestring, "linear") == 0) {
                    const cJSON *lo = member(item, "minimum");
                    const cJSON *hi = member(item, "maximum");
                    ok = cJSON_IsNumber(lo) && cJSON_IsNumber(hi) && lo->valueint <= hi->valueint &&
                         member(item, "choices") == nullptr;
                } else if (ok && std::strcmp(kind->valuestring, "choices") == 0) {
                    const cJSON *ch = member(item, "choices");
                    ok = cJSON_IsArray(ch) && cJSON_GetArraySize(ch) >= 1 && member(item, "minimum") == nullptr;
                    for (const cJSON *c = ok ? ch->child : nullptr; c && ok; c = c->next) {
                        ok = cJSON_IsString(member(c, "value")) && cJSON_IsString(member(c, "label"));
                    }
                } else {
                    ok = false;
                }
                if (ok && id == CameraModelId::E650) {
                    ok = names.insert(name->valuestring).second;
                }
            }
            if (!ok) {
                std::printf("FAIL osd item %zu model %s: %s\n", i, ccam::devices::camModelKey(id), n ? buf : "(overflow)");
                all_ok = false;
            }
            cJSON_Delete(item);
        }
    }
    expect(all_ok, "osd catalog items valid for every model");
    std::printf("INFO osd item max %zu bytes of %zu\n", max_item, kOsdItemBuf);
    expect(max_item + 256 < kOsdItemBuf, "osd item buffer has headroom");
    char one[8];
    expect(renderOsdItem(CameraModelId::E650, 0, one, sizeof(one)) == 0, "osd item small buffer reports overflow");
    expect(renderOsdItem(CameraModelId::E650, count, one, sizeof(one)) == 0, "osd item index out of range");

    /* AGC: шкала зависит от модели */
    size_t table_n = 0;
    const auto *table = ccam::devices::osdParamTable(table_n);
    for (size_t i = 0; i < table_n; ++i) {
        if (table[i].agc) {
            char a[kOsdItemBuf];
            char b[kOsdItemBuf];
            renderOsdItem(CameraModelId::E650, i, a, sizeof(a));
            renderOsdItem(CameraModelId::He870, i, b, sizeof(b));
            expect(std::strcmp(a, b) != 0, "osd agc scale differs between studio and HE");
        }
    }
}

/** Находки: расхождения каталога и capability по моделям. Информация, не отказ. */
void test_catalog_findings()
{
    for (CameraModelId id : kModels) {
        const CamCaps caps = ccam::devices::camCapsFor(id);
        const auto &cat = ccam::devices::camParamCatalog(id);
        const struct {
            const char *name;
            bool in_ccam_catalog;
            bool capability;
        } rows[] = {
            {"synchro", cat.synchro.choice_count > 0 || cat.synchro.max_u > 0, caps.synchro},
            {"gamma", cat.gamma.choice_count > 0, caps.gamma},
            {"agc_ceiling", cat.agc_max.choice_count > 0, caps.agc_max},
            {"master_detail", cat.total_dtl.choice_count > 0, caps.total_dtl},
            {"genlock", cat.genlock.choice_count > 0, caps.genlock},
        };
        for (const auto &r : rows) {
            if (r.in_ccam_catalog != r.capability) {
                std::printf("INFO finding %s: %s ccam catalog=%d capability=%d (REST omits it)\n",
                            ccam::devices::camModelKey(id), r.name, r.in_ccam_catalog, r.capability);
            }
        }
    }
    expect(true, "catalog findings listed");
}

/* ------------------------------------------------------------------------------------- */

void test_query_parser()
{
    ValuesQuery q;
    expect(parseValuesQuery("", &q) && q.scope == Scope::Full && !q.filter.active(), "values query empty");
    expect(parseValuesQuery(nullptr, &q) && q.scope == Scope::Full, "values query null");
    expect(parseValuesQuery("scope=dependencies", &q) && q.scope == Scope::Dependencies, "values scope dependencies");
    expect(parseValuesQuery("scope=full&name=gain_mode&name=iris", &q) && q.filter.count == 2 &&
               std::strcmp(q.filter.names[0], "gain_mode") == 0 && std::strcmp(q.filter.names[1], "iris") == 0,
           "values names repeated");
    expect(parseValuesQuery("name=osd.knee", &q) && q.filter.matches("osd.knee") && !q.filter.matches("osd"), "values name osd");
    expect(parseValuesQuery("name=a%2Eb", &q) && q.filter.matches("a.b"), "values percent decoding");
    expect(!parseValuesQuery("scope=other", &q), "values bad scope");
    expect(!parseValuesQuery("scope=full&scope=full", &q), "values repeated scope");
    expect(!parseValuesQuery("scope=", &q), "values empty scope");
    expect(!parseValuesQuery("name=", &q), "values empty name");
    expect(!parseValuesQuery("name", &q), "values key without value");
    expect(!parseValuesQuery("foo=1", &q), "values unknown key");
    expect(!parseValuesQuery("name=%zz", &q), "values bad escape");
    expect(!parseValuesQuery("name=%00", &q), "values NUL escape");
    expect(!parseValuesQuery(("name=" + std::string(65, 'a')).c_str(), &q), "values name over 64");
    expect(parseValuesQuery(("name=" + std::string(64, 'a')).c_str(), &q), "values name exactly 64");
    std::string many;
    for (size_t i = 0; i <= kMaxNameFilter; ++i) {
        many += (i ? "&name=n" : "name=n") + std::to_string(i);
    }
    expect(!parseValuesQuery(many.c_str(), &q), "values too many names");
}

/* ------------------------------------------------------------------------------------- */

struct StreamRun {
    std::vector<std::string> lines;
    std::vector<size_t> bus_frames_per_slot;
};

/** Цикл как в http_camera_get_values: те же вызовы core, без HTTP. */
StreamRun run_stream(Rig &rig, Scope scope, const NameFilter *filter)
{
    StreamRun run;
    char line[320];
    auto push = [&](size_t n) {
        if (n == 0) {
            std::printf("FAIL line overflow\n");
            ++g_fails;
            return;
        }
        run.lines.push_back(line);
    };
    push(renderStartLine(scope, rig.id, line, sizeof(line)));
    ValueStream stream(rig.id, rig.cam->capabilities(), scope, filter);
    size_t index = 0;
    bool emit = false;
    bool changed = false;
    Phase phase = Phase::Primary;
    while (stream.next(&index, &emit, &phase, &changed)) {
        Sample s;
        stream.read(*rig.cam, index, &s);
        if (emit) {
            if (changed) {
                push(renderPhaseLine(phase, line, sizeof(line)));
            }
            push(renderSampleLine(s, line, sizeof(line)));
        }
        if (stream.linkFailed()) {
            push(renderEndLine(false, stream.failReason(), line, sizeof(line)));
            return run;
        }
    }
    push(renderEndLine(true, EndReason::None, line, sizeof(line)));
    return run;
}

/** Строка потока по схеме CameraValueLine: возвращает событие или пусто. */
std::string line_event(const std::string &text, std::string *why)
{
    if (text.empty() || text.back() != '\n') {
        *why = "no LF";
        return "";
    }
    cJSON *root = parse(text.substr(0, text.size() - 1));
    if (!root) {
        *why = "not json";
        return "";
    }
    std::string event;
    const cJSON *ev = member(root, "event");
    if (!cJSON_IsString(ev)) {
        *why = "no event";
        cJSON_Delete(root);
        return "";
    }
    event = ev->valuestring;
    bool ok = true;
    if (event == "start") {
        const char *k[] = {"event", "scope", "camera", nullptr};
        ok = !http_reject_unknown(root, k) && cJSON_IsString(member(root, "scope")) && cJSON_IsString(member(root, "camera"));
    } else if (event == "phase") {
        const char *k[] = {"event", "phase", nullptr};
        const cJSON *p = member(root, "phase");
        ok = !http_reject_unknown(root, k) && cJSON_IsString(p) &&
             (!std::strcmp(p->valuestring, "primary") || !std::strcmp(p->valuestring, "dependent") ||
              !std::strcmp(p->valuestring, "remaining"));
    } else if (event == "sample") {
        const cJSON *name = member(root, "name");
        const cJSON *val = member(root, "value");
        const cJSON *err = member(root, "error");
        const bool one = (val != nullptr) != (err != nullptr);
        const char *k[] = {"event", "name", "value", "error", nullptr};
        ok = !http_reject_unknown(root, k) && one && cJSON_IsString(name) && std::strlen(name->valuestring) >= 1 &&
             std::strlen(name->valuestring) <= 64 &&
             (!val || cJSON_IsString(val) || cJSON_IsNumber(val) || cJSON_IsBool(val)) &&
             (!err || (cJSON_IsString(err) && (!std::strcmp(err->valuestring, "device_timeout") ||
                                               !std::strcmp(err->valuestring, "device_io") ||
                                               !std::strcmp(err->valuestring, "device_rejected") ||
                                               !std::strcmp(err->valuestring, "buffer") ||
                                               !std::strcmp(err->valuestring, "internal"))));
    } else if (event == "end") {
        const cJSON *c = member(root, "complete");
        const cJSON *r = member(root, "reason");
        const char *k[] = {"event", "complete", "reason", nullptr};
        ok = !http_reject_unknown(root, k) && cJSON_IsBool(c);
        if (ok) {
            if (cJSON_IsTrue(c)) {
                ok = r == nullptr;
            } else {
                ok = cJSON_IsString(r) && (!std::strcmp(r->valuestring, "camera_unavailable") ||
                                           !std::strcmp(r->valuestring, "device_timeout") ||
                                           !std::strcmp(r->valuestring, "device_io") || !std::strcmp(r->valuestring, "buffer"));
            }
        }
    } else {
        ok = false;
    }
    if (!ok) {
        *why = "schema: " + text;
        event.clear();
    }
    cJSON_Delete(root);
    return event;
}

std::string find_sample(const StreamRun &run, const char *name)
{
    const std::string needle = std::string("\"name\":\"") + name + "\"";
    for (const auto &l : run.lines) {
        if (l.find("\"event\":\"sample\"") != std::string::npos && l.find(needle) != std::string::npos) {
            return l;
        }
    }
    return "";
}

void test_stream()
{
    /* имена образцов: у каждого ключа таблицы опроса ccam есть имя, имена не повторяются */
    size_t n = 0;
    const auto *poll = ccam::devices::camMenuPoll(n);
    std::set<std::string> names;
    bool all_named = true;
    for (size_t i = 0; i < n; ++i) {
        const char *name = sampleNameForKey(poll[i].key);
        if (!name || !names.insert(name).second) {
            std::printf("FAIL sample name for key %s\n", poll[i].key);
            all_named = false;
        }
    }
    expect(all_named && names.size() == n, "every ccam poll key has a unique sample name");
    expect(sampleNameForKey("nope") == nullptr, "unknown poll key has no sample name");
    {
        /* core-имена из контракта; shading в таблице опроса ccam нет */
        const char *core[] = {"shutter", "synchro", "gain_mode", "gain_step", "iris_mode", "iris", "nd", "white_balance",
                              "chroma", "red_gain", "blue_gain", "red_pedestal", "blue_pedestal", "master_pedestal",
                              "detail", "hd_detail", "master_detail", "gamma", "agc_ceiling", "noise_reduction",
                              "shading", "bars", "polarity", "scan", "digital_gain", "metering_area", "metering_peak",
                              "scene", "genlock", "focus", "menu", "model", "version"};
        for (const char *c : core) {
            if (!names.count(c)) {
                std::printf("INFO finding: contract sample name '%s' is not produced (no ccam poll entry)\n", c);
            }
        }
        for (const auto &nm : names) {
            const bool osd = nm.rfind("osd.", 0) == 0;
            bool in_core = false;
            for (const char *c : core) {
                in_core = in_core || nm == c;
            }
            expect(osd || in_core, ("sample name allowed by contract: " + nm).c_str());
        }
    }

    /* полный проход: AGC выключен, iris manual, shutter synchro, AWC mem */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.answers["QGU"] = "OGU:0D"; /* manual 5 dB */
        rig.stream.answers["QAW"] = "OAW:2";  /* AWC A: gate awc:mem */
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        bool schema = true;
        std::string last_event;
        std::vector<std::string> phases;
        for (const auto &l : run.lines) {
            std::string why;
            const std::string ev = line_event(l, &why);
            if (ev.empty()) {
                std::printf("FAIL stream line: %s\n", why.c_str());
                schema = false;
            }
            if (ev == "phase") {
                phases.push_back(l);
            }
            last_event = ev;
        }
        expect(schema, "full stream lines match CameraValueLine");
        expect(!run.lines.empty() && run.lines[0].find("\"event\":\"start\"") != std::string::npos, "first line is start");
        expect(last_event == "end" && run.lines.back() == "{\"event\":\"end\",\"complete\":true}\n", "stream ends with complete true");
        expect(phases.size() == 3 && phases[0].find("primary") != std::string::npos && phases[1].find("dependent") != std::string::npos &&
                   phases[2].find("remaining") != std::string::npos,
               "phases primary, dependent, remaining");
        expect_str(find_sample(run, "gain_mode"), "{\"event\":\"sample\",\"name\":\"gain_mode\",\"value\":\"manual\"}\n", "gain_mode manual");
        expect_str(find_sample(run, "gain_step"), "{\"event\":\"sample\",\"name\":\"gain_step\",\"value\":5}\n", "gain_step from cached QGU");
        expect(find_sample(run, "agc_ceiling").empty(), "agc_ceiling gated off while gain is manual");
        expect_str(find_sample(run, "shutter"), "{\"event\":\"sample\",\"name\":\"shutter\",\"value\":\"11\"}\n", "shutter token is decimal wire");
        expect(!find_sample(run, "synchro").empty(), "synchro read when shutter is Synchro");
        expect(!find_sample(run, "red_gain").empty() && find_sample(run, "red_gain").find("\"value\":0}") != std::string::npos,
               "paint gain read with offset 0 for code 1E");
        expect(!find_sample(run, "red_pedestal").empty(), "pedestal read while AWC is not a preset");
        expect(find_sample(run, "osd.atw").empty(), "atw speed gated off while AWC is memory A");
        {
            Rig preset(CameraModelId::E650);
            preset.stream.answers["QAW"] = "OAW:4"; /* 3200K preset */
            const StreamRun p = run_stream(preset, Scope::Full, nullptr);
            expect(find_sample(p, "red_gain").empty() && find_sample(p, "red_pedestal").empty(),
                   "paint values gated off for a preset white balance");
            Rig atw(CameraModelId::E650);
            atw.stream.answers["QAW"] = "OAW:0";
            const StreamRun a = run_stream(atw, Scope::Full, nullptr);
            expect(!find_sample(a, "osd.atw").empty(), "atw speed read while AWC is ATW");
        }
        expect(!find_sample(run, "master_pedestal").empty(), "master pedestal read");
        expect_str(find_sample(run, "iris_mode"), "{\"event\":\"sample\",\"name\":\"iris_mode\",\"value\":\"manual\"}\n", "iris mode manual");
        expect(!find_sample(run, "iris").empty(), "iris read when manual");
        expect_str(find_sample(run, "chroma"), "{\"event\":\"sample\",\"name\":\"chroma\",\"value\":2}\n", "chroma QCG 5 is +2");
        expect_str(find_sample(run, "bars"), "{\"event\":\"sample\",\"name\":\"bars\",\"value\":\"picture\"}\n", "bars picture");
        expect_str(find_sample(run, "polarity"), "{\"event\":\"sample\",\"name\":\"polarity\",\"value\":true}\n", "polarity boolean");
        expect_str(find_sample(run, "scan"), "{\"event\":\"sample\",\"name\":\"scan\",\"value\":\"frame_2\"}\n", "scan frame_2");
        expect_str(find_sample(run, "model"), "{\"event\":\"sample\",\"name\":\"model\",\"value\":\"AW-E650\"}\n", "model text");
        expect(find_sample(run, "master_detail").empty(), "master_detail skipped when capability false");
        expect(!find_sample(run, "osd.knee").empty() && find_sample(run, "osd.knee").find("\"value\":\"01\"") != std::string::npos,
               "osd.knee is a catalog token");
    }

    /* AGC включён: agc_ceiling читается, gain_step нет, iris auto → без iris */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.answers["QGU"] = "OGU:80";
        rig.stream.answers["QRS"] = "ORS:1";
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect_str(find_sample(run, "gain_mode"), "{\"event\":\"sample\",\"name\":\"gain_mode\",\"value\":\"agc\"}\n", "gain_mode agc");
        expect(find_sample(run, "gain_step").empty(), "gain_step gated off under AGC");
        expect(!find_sample(run, "agc_ceiling").empty(), "agc_ceiling read under AGC");
        expect(find_sample(run, "iris").empty(), "iris gated off under auto iris");
    }

    /* ошибка одного параметра: строка с error, поток идёт дальше, complete true */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.silent.insert("QDT");
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect_str(find_sample(run, "detail"), "{\"event\":\"sample\",\"name\":\"detail\",\"error\":\"device_timeout\"}\n",
                   "failed sample carries error and no value");
        expect(!find_sample(run, "hd_detail").empty() || !ccam::devices::camCapsFor(CameraModelId::E650).hd_detail,
               "stream continues after one failed sample");
        expect(!find_sample(run, "gamma").empty(), "later samples still read");
        expect(run.lines.back() == "{\"event\":\"end\",\"complete\":true}\n", "one failed sample does not end the stream");
    }

    /* связь потеряна: подряд Timeout */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.all_silent = true;
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect(run.lines.back() == "{\"event\":\"end\",\"complete\":false,\"reason\":\"device_timeout\"}\n",
               "dead link ends with complete false and device_timeout");
        std::string why;
        expect(!line_event(run.lines.back(), &why).empty(), "end line matches schema");
        int samples = 0;
        for (const auto &l : run.lines) {
            samples += l.find("\"event\":\"sample\"") != std::string::npos;
        }
        expect(samples == static_cast<int>(kLinkFailStreak), "stream stops after the failure streak");
    }
    {
        /* мусорный ответ → device_io, и тоже закрывает поток */
        Rig rig(CameraModelId::E650);
        rig.stream.answers["QGU"] = "OGU";
        rig.stream.answers["QSH"] = "OSH";
        rig.stream.answers["QRS"] = "ORS";
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect(run.lines.back() == "{\"event\":\"end\",\"complete\":false,\"reason\":\"device_io\"}\n",
               "garbled replies end with device_io");
    }
    {
        /* сбой, потом успех сбрасывает счётчик */
        Rig rig(CameraModelId::E650);
        rig.stream.silent.insert("QGU");
        rig.stream.silent.insert("QSH");
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect(run.lines.back() == "{\"event\":\"end\",\"complete\":true}\n", "two failures then success keep the stream alive");
        expect(find_sample(run, "gain_step").empty() && find_sample(run, "agc_ceiling").empty(),
               "unknown gain state skips gain-gated values");
        expect(find_sample(run, "synchro").empty(), "unknown shutter state skips synchro");
    }

    /* scope=dependencies */
    {
        Rig rig(CameraModelId::E650);
        rig.stream.answers["QGU"] = "OGU:80";
        const StreamRun run = run_stream(rig, Scope::Dependencies, nullptr);
        bool schema = true;
        for (const auto &l : run.lines) {
            std::string why;
            if (line_event(l, &why).empty()) {
                schema = false;
                std::printf("FAIL dep line %s\n", why.c_str());
            }
        }
        expect(schema, "dependencies lines match schema");
        expect(run.lines[0] == "{\"event\":\"start\",\"scope\":\"dependencies\",\"camera\":\"e650\"}\n", "dependencies start line");
        expect(find_sample(run, "gain_mode").empty() && find_sample(run, "shutter").empty(), "primary values stay silent in dependencies scope");
        expect(find_sample(run, "chroma").empty() && find_sample(run, "model").empty(), "remaining phase absent in dependencies scope");
        expect(!find_sample(run, "agc_ceiling").empty(), "dependency agc_ceiling read");
        bool only_dep = true;
        for (const auto &l : run.lines) {
            if (l.find("\"event\":\"phase\"") != std::string::npos && l.find("dependent") == std::string::npos) {
                only_dep = false;
            }
        }
        expect(only_dep, "dependencies scope emits only the dependent phase");
        for (const auto &f : rig.stream.frames) {
            expect(f != "QDT" && f != "QCG", ("dependencies scope does not query " + f).c_str());
        }
    }

    /* фильтр name */
    {
        Rig rig(CameraModelId::E650);
        ValuesQuery q;
        parseValuesQuery("name=chroma&name=gain_step", &q);
        const StreamRun run = run_stream(rig, Scope::Full, &q.filter);
        expect(!find_sample(run, "chroma").empty() && !find_sample(run, "gain_step").empty(), "name filter keeps requested samples");
        expect(find_sample(run, "detail").empty() && find_sample(run, "shutter").empty() && find_sample(run, "gain_mode").empty(),
               "name filter drops the rest (primary read silently)");
        expect(rig.stream.frames.size() <= 8, "name filter limits bus traffic");
        ValuesQuery none;
        parseValuesQuery("name=nonexistent", &none);
        Rig rig2(CameraModelId::E650);
        const StreamRun empty = run_stream(rig2, Scope::Full, &none.filter);
        expect(empty.lines.size() == 2 && rig2.stream.frames.empty(), "unknown name reads nothing");
    }

    /* модели с capability false не читают соответствующие значения */
    {
        Rig rig(CameraModelId::He130);
        const StreamRun run = run_stream(rig, Scope::Full, nullptr);
        expect(find_sample(run, "synchro").empty() && find_sample(run, "genlock").empty() && find_sample(run, "agc_ceiling").empty(),
               "HE130 stream skips synchro, genlock, agc_ceiling");
        expect(!find_sample(run, "gamma").empty(), "HE130 stream reads gamma");
        bool he_gate = true; /* HE AWC: mem gate is codes 1 and 2 */
        (void)he_gate;
    }
}

} // namespace

int main()
{
    test_table_vs_contract();
    test_source_order();
    test_body_parsing();
    test_wire_conversion();
    test_camera_exchange_integrity();
    test_menu_keys_and_samples();
    test_catalogs();
    test_catalog_findings();
    test_query_parser();
    test_stream();
    if (g_fails != 0) {
        std::printf("%d failed\n", g_fails);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
