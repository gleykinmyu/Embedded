/**
 * Хост-тест REST aim/optics/presets: разбор тел/query, пути пресетов, unit-оптика, recall.
 */

#include "devices/models/ph350.hpp"
#include "http_head_core.hpp"
#include "http_json.h"
#include "motion_axes.hpp"
#include "transport/transport.hpp"
#include "transport/types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {

int g_fails = 0;
uint32_t g_ms = 0;
int64_t g_us = 0;

uint32_t now_ms() { return g_ms; }
int64_t now_us() { return g_us; }

void reset_clock()
{
    g_ms = 0;
    g_us = 1000000;
}

class DepthLock final : public BIF::ILockable {
protected:
    void lock() override {}
    void unlock() override {}
};

class WireStream final : public BIF::IByteStream {
public:
    std::string wire;
    int writes{0};
    int fail_write_after{0};

    size_t write(const uint8_t *data, size_t size) override
    {
        ++writes;
        if (fail_write_after > 0 && writes >= fail_write_after) {
            return 0;
        }
        wire.append(reinterpret_cast<const char *>(data), size);
        return size;
    }
    size_t read(uint8_t *, size_t) override { return 0; }
    size_t available() const override { return 0; }
    size_t availableForWrite() const override { return 64; }
    void purge() override {}
    void purgeOutput() override {}
    bool flushTx() override { return true; }
    void flush() override {}
    bool open(uint32_t) override { return true; }
    void close() override {}
    bool isOpen() override { return true; }
    Status getStatus() override { return Status::OK; }
    void clearErrors() override {}
};

struct Rig {
    DepthLock lock;
    WireStream stream;
    ccam::Transport bus;
    ccam::devices::Ph350Pt head;
    MotionAxes motion;

    Rig() : bus(stream, &now_ms, lock), head(bus) {}
};

void expect(bool cond, const char *name)
{
    if (!cond) {
        std::printf("FAIL %s\n", name);
        ++g_fails;
    } else {
        std::printf("PASS %s\n", name);
    }
}

cJSON *obj(const char *json)
{
    char err[48] = {};
    cJSON *root = nullptr;
    expect(http_parse_object(json, std::strlen(json), &root, err, sizeof(err)), "json parse");
    return root;
}

std::string read_file(const char *path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void test_parse_aim_target()
{
    head_api::AimTarget target{};
    cJSON *root = obj("{\"pan\":0,\"tilt\":65535}");
    expect(head_api::parseAimTarget(root, &target) && target.pan == 0 && target.tilt == 65535,
           "aim target bounds ok");
    cJSON_Delete(root);
    root = obj("{\"pan\":-1,\"tilt\":0}");
    expect(!head_api::parseAimTarget(root, &target), "aim pan negative");
    cJSON_Delete(root);
    root = obj("{\"pan\":65536,\"tilt\":0}");
    expect(!head_api::parseAimTarget(root, &target), "aim pan too large");
    cJSON_Delete(root);
    root = obj("{\"pan\":0}");
    expect(!head_api::parseAimTarget(root, &target), "aim missing tilt");
    cJSON_Delete(root);
    root = obj("{\"pan\":0,\"tilt\":0,\"extra\":1}");
    expect(!head_api::parseAimTarget(root, &target), "aim unknown key");
    cJSON_Delete(root);
}

void test_parse_optics_target()
{
    head_api::OpticsTarget target{};
    cJSON *root = obj("{\"zoom\":1}");
    expect(head_api::parseOpticsTarget(root, &target) && target.zoom && target.zoom_v == 1,
           "optics single axis");
    cJSON_Delete(root);
    root = obj("{\"zoom\":null}");
    expect(!head_api::parseOpticsTarget(root, &target), "optics null axis");
    cJSON_Delete(root);
    root = obj("{}");
    expect(!head_api::parseOpticsTarget(root, &target), "optics empty object");
    cJSON_Delete(root);
}

void test_preset_path_segment()
{
    uint8_t n = 0;
    const char *rest = nullptr;
    expect(head_api::parsePresetPathSegment("1", &rest, &n) && n == 1 && rest[0] == '\0', "preset path 1");
    expect(head_api::parsePresetPathSegment("99", &rest, &n) && n == 99, "preset path 99");
    expect(!head_api::parsePresetPathSegment("0", &rest, &n), "preset path 0");
    expect(!head_api::parsePresetPathSegment("100", &rest, &n), "preset path 100");
    expect(!head_api::parsePresetPathSegment("01", &rest, &n), "preset path leading zero");
    expect(!head_api::parsePresetPathSegment("1a", &rest, &n), "preset path suffix");
    expect(!head_api::parsePresetPathSegment("", &rest, &n), "preset path empty");
}

void test_aim_view_query()
{
    head_api::AimViewKind view{};
    bool invalid = false;
    expect(head_api::parseAimViewQuery(nullptr, &view, &invalid) && view == head_api::AimViewKind::Control &&
               !invalid,
           "aim view default");
    expect(head_api::parseAimViewQuery("view=displayed", &view, &invalid) &&
               view == head_api::AimViewKind::Displayed,
           "aim view displayed");
    expect(!head_api::parseAimViewQuery("view=other", &view, &invalid) && invalid, "aim view invalid");
}

void test_lens_units_roundtrip()
{
    expect(ccam::ptLensToNorm(ccam::normToPtLens(0)) == 0, "optics unit min roundtrip");
    expect(ccam::ptLensToNorm(ccam::normToPtLens(65535)) == 65535, "optics unit max roundtrip");
}

void test_recall_sequence()
{
    int step = 0;
    const head_api::RecallResult ok = head_api::recallSequence(
        [&] {
            ++step;
            return ccam::Status::Ok;
        },
        [&] {
            ++step;
            return ccam::Status::Ok;
        },
        [&] { ++step; });
    expect(ok.status == ccam::Status::Ok && step == 3, "recall order halt recall note");
    step = 0;
    const head_api::RecallResult halt_fail = head_api::recallSequence(
        [&] {
            ++step;
            return ccam::Status::Timeout;
        },
        [&] {
            ++step;
            return ccam::Status::Ok;
        },
        [&] { ++step; });
    expect(halt_fail.status == ccam::Status::Timeout && step == 1, "recall abort on halt fail");
}

void test_store_preset_leaves_lease()
{
    reset_clock();
    Rig rig;
    constexpr int64_t lease = 500000;
    expect(rig.motion.drive(rig.head, &now_us, pt::Axis::Pan, 20, lease) == ccam::Status::Ok, "pan lease for store");
    const auto mode_before = rig.motion.slot(pt::Axis::Pan).mode;
    const int bus_before = rig.stream.writes;
    const ccam::Status st = rig.head.savePreset(1);
    expect(st == ccam::Status::Ok, "savePreset on wire");
    expect(rig.motion.slot(pt::Axis::Pan).mode == mode_before, "preset save leaves lease alone");
    expect(rig.stream.writes > bus_before, "savePreset sends a frame");
}

void test_aim_stops_pan_tilt_before_pt()
{
    reset_clock();
    Rig rig;
    constexpr pt::Axis kAim[] = {pt::Axis::Pan, pt::Axis::Tilt};
    expect(rig.motion.drive(rig.head, &now_us, pt::Axis::Pan, 30, 400000) == ccam::Status::Ok, "pan moving for aim");
    const int before = rig.stream.writes;
    bool set_pt_called = false;
    const ccam::Status st = head_api::absoluteAimSequence(
        [] {}, [&] { return rig.motion.stopAxes(rig.head, &now_us, kAim, 2); },
        [&] {
            set_pt_called = true;
            return ccam::Status::Ok;
        });
    expect(st == ccam::Status::Ok && set_pt_called, "aim stop then setPT");
    expect(rig.stream.writes > before, "aim stop sends STOP before setPT");
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Idle, "pan stopped for aim");
}

void test_aim_skips_pt_when_stop_fails()
{
    int set_pt_calls = 0;
    const ccam::Status st = head_api::absoluteAimSequence(
        [] {}, [] { return ccam::Status::Timeout; },
        [&] {
            ++set_pt_calls;
            return ccam::Status::Ok;
        });
    expect(st == ccam::Status::Timeout && set_pt_calls == 0, "aim skips setPT when STOP fails");
}

void test_static_wiring()
{
    const std::string api = read_file("src/http_api.cpp");
    expect(api.find("http_get_aim") != std::string::npos && api.find("http_put_aim") != std::string::npos,
           "api routes aim handlers");
    expect(api.find("http_patch_optics") != std::string::npos, "api routes optics patch");
    const std::string head = read_file("src/http_head.cpp");
    expect(head.find("admitMotion") != std::string::npos && head.find("setAbsoluteAim") != std::string::npos,
           "put aim uses motion gate and shared setAbsoluteAim");
    expect(head.find("admitMotion") != std::string::npos && head.find("recallPreset") != std::string::npos,
           "preset recall uses gate and shared recallPreset");
    expect(head.find("setAbsoluteAim") != std::string::npos, "rest set_pt uses shared aim");
    expect(head.find("recallPreset") != std::string::npos, "rest recall uses shared recallPreset");
    expect(head.find("storePreset") != std::string::npos, "rest save uses storePreset");
    expect(read_file("src/cli_eth01.cpp").find("pt_.recallPreset") != std::string::npos,
           "cli recall uses shared recallPreset");
    expect(read_file("src/cli_eth01.cpp").find("storePreset") != std::string::npos, "cli save uses storePreset");
    expect(head.find("storePreset") != std::string::npos, "rest store uses storePreset");
    expect(read_file("src/ph350_ctrl.cpp").find("stopAxes(kAimAxes") != std::string::npos,
           "shared aim stops pan and tilt");
    const std::string session = read_file("src/http_session.cpp");
    expect(session.find("require_operator") != std::string::npos && session.find("gate_operator") == std::string::npos,
           "session gate uses bool helper");
}

} // namespace

int main()
{
    test_parse_aim_target();
    test_parse_optics_target();
    test_preset_path_segment();
    test_aim_view_query();
    test_lens_units_roundtrip();
    test_recall_sequence();
    test_store_preset_leaves_lease();
    test_aim_stops_pan_tilt_before_pt();
    test_aim_skips_pt_when_stop_fails();
    test_static_wiring();
    if (g_fails == 0) {
        std::printf("all passed\n");
        return 0;
    }
    std::printf("%d failed\n", g_fails);
    return 1;
}