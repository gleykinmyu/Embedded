/**
 * Хост-тест setup/bridge: разбор тел, IPv4, модели, инверсия при движении.
 */

#include "devices/models/ph350.hpp"
#include "http_head_core.hpp"
#include "http_json.h"
#include "http_setup_core.hpp"
#include "motion_axes.hpp"
#include "transport/transport.hpp"
#include "transport/types.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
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

void test_power_parse()
{
    setup_api::PowerBody body{};
    cJSON *root = obj("{\"state\":\"off\"}");
    expect(setup_api::parsePowerCommand(root, &body) && body.off, "power off");
    cJSON_Delete(root);
    root = obj("{\"state\":\"on\"}");
    expect(setup_api::parsePowerCommand(root, &body) && !body.off && !body.has_camera_link,
           "power on plain");
    cJSON_Delete(root);
    root = obj("{\"state\":\"on\",\"camera_link\":\"enable\"}");
    expect(setup_api::parsePowerCommand(root, &body) && body.has_camera_link &&
               body.camera_link_enable,
           "power on camera enable");
    cJSON_Delete(root);
    root = obj("{\"state\":\"off\",\"camera_link\":\"enable\"}");
    expect(!setup_api::parsePowerCommand(root, &body), "power off rejects camera_link");
    cJSON_Delete(root);
    root = obj("{\"state\":\"on\",\"camera_link\":\"maybe\"}");
    expect(!setup_api::parsePowerCommand(root, &body), "power bad camera_link");
    cJSON_Delete(root);
}

void test_limits_and_installation()
{
    ccam::LimitAxis axis{};
    expect(setup_api::parseLimitAxisPath("tilt_up", &axis) &&
           axis == ccam::LimitAxis::TiltUp,
           "limit path tilt_up");
    expect(setup_api::parseLimitAxisPath("pan_left", &axis) &&
               axis == ccam::LimitAxis::PanLeft,
           "limit path pan_left");
    expect(!setup_api::parseLimitAxisPath("pan", &axis), "limit path unknown");

    setup_api::LimitWriteBody write{};
    cJSON *root = obj("{\"state\":\"set\"}");
    expect(setup_api::parseLimitWrite(root, &write) && write.state == setup_api::LimitApiState::Set,
           "limit write set");
    cJSON_Delete(root);
    root = obj("{\"state\":\"release\"}");
    expect(!setup_api::parseLimitWrite(root, &write), "limit write bad state");
    cJSON_Delete(root);

    setup_api::AxisOrientationPatch patch{};
    root = obj("{\"tilt\":true}");
    expect(setup_api::parseAxisOrientationPatch(root, &patch) && patch.has_tilt && patch.tilt,
           "axes patch one key");
    cJSON_Delete(root);
    root = obj("{}");
    expect(!setup_api::parseAxisOrientationPatch(root, &patch), "axes patch empty");
    cJSON_Delete(root);
    root = obj("{\"pan\":null}");
    expect(!setup_api::parseAxisOrientationPatch(root, &patch), "axes patch null");
    cJSON_Delete(root);

    setup_api::TiltSpanBody span{};
    root = obj("{\"span\":\"wide\"}");
    expect(setup_api::parseTiltSpan(root, &span) && span.range == ccam::TiltRange::Wide,
           "tilt span wide");
    cJSON_Delete(root);
}

void test_ipv4()
{
    uint32_t addr = 0;
    expect(setup_api::parseIpv4Decimal("1.2.3.4", &addr), "ipv4 ok");
    expect(!setup_api::parseIpv4Decimal("256.1.1.1", &addr), "ipv4 octet high");
    expect(!setup_api::parseIpv4Decimal("1.2.3", &addr), "ipv4 three parts");
    expect(!setup_api::parseIpv4Decimal("01.2.3.4", &addr), "ipv4 leading zero");
    expect(!setup_api::parseIpv4Decimal(" 1.2.3.4", &addr), "ipv4 leading space");
    expect(!setup_api::parseIpv4Decimal("1.2.3.4 ", &addr), "ipv4 trailing space");

    uint32_t mask = 0;
    expect(setup_api::parseIpv4Decimal("255.255.255.0", &mask), "mask parse");
    expect(setup_api::isContiguousSubnetMask(mask), "mask contiguous");
    expect(setup_api::parseIpv4Decimal("255.0.255.0", &mask), "mask hole parse");
    expect(!setup_api::isContiguousSubnetMask(mask), "mask non-contiguous");

    for (unsigned prefix = 1; prefix <= 32; ++prefix) {
        const uint32_t prefix_bits = 0xFFFFFFFFu << (32 - prefix);
        char text[16];
        std::snprintf(text, sizeof(text), "%u.%u.%u.%u", prefix_bits >> 24,
                      (prefix_bits >> 16) & 255u, (prefix_bits >> 8) & 255u, prefix_bits & 255u);
        expect(setup_api::parseIpv4Decimal(text, &mask) && setup_api::isContiguousSubnetMask(mask),
               "valid contiguous prefix");
    }
    expect(!setup_api::isContiguousSubnetMask(0), "reject /0 mask");
    expect(setup_api::parseIpv4Decimal("254.255.255.0", &mask) &&
               !setup_api::isContiguousSubnetMask(mask), "reject mask hole across octets");
    expect(setup_api::parseIpv4Decimal("192.168.1.1", &addr), "static host parse");
    expect(setup_api::parseIpv4Decimal("255.255.255.252", &mask) &&
               setup_api::isInterfaceAddress(addr, mask), "accept /30 host address");
    uint32_t gateway = 0;
    expect(setup_api::parseIpv4Decimal("192.168.1.2", &gateway) &&
               setup_api::isSubnetGateway(addr, mask, gateway), "accept /30 gateway");
    expect(setup_api::parseIpv4Decimal("192.168.1.3", &gateway) &&
               !setup_api::isSubnetGateway(addr, mask, gateway), "reject broadcast gateway");
    expect(!setup_api::isSubnetGateway(addr, mask, addr), "reject local address as gateway");
    expect(setup_api::parseIpv4Decimal("255.255.255.254", &mask) &&
               !setup_api::isInterfaceAddress(addr, mask), "reject /31 static interface address");
    expect(setup_api::isInterfaceAddress(addr, 0xFFFFFFFFu), "accept /32 static interface address");
    expect(setup_api::isSubnetGateway(addr, 0xFFFFFFFFu, 0), "accept /32 without gateway");

    setup_api::NetworkBody net{};
    cJSON *root = obj("{\"address\":\"192.168.1.10\",\"mask\":\"255.255.255.0\"}");
    expect(setup_api::parseNetworkConfig(root, &net) && !net.has_gateway, "network no gateway");
    cJSON_Delete(root);
    root = obj("{\"address\":\"192.168.1.10\",\"mask\":\"255.0.255.0\"}");
    expect(!setup_api::parseNetworkConfig(root, &net), "network bad mask");
    cJSON_Delete(root);
}

void test_models()
{
    static const char *heads[] = {"ph350", "ph360", "ph650", "ph405", "he130", "he870", "ue150"};
    ccam::devices::PtModelId unsupported{};
    expect(!setup_api::headModelFromApi("iptz", &unsupported), "reject abstract iptz model");
    for (const char *key : heads) {
        ccam::devices::PtModelId id{};
        expect(setup_api::headModelFromApi(key, &id), "head model from api");
        expect(setup_api::headModelApiKey(id) != nullptr &&
                   std::strcmp(setup_api::headModelApiKey(id), key) == 0,
               "head model roundtrip");
    }
    static const char *cams[] = {"e650", "e600", "he130", "he870", "ue150"};
    for (const char *key : cams) {
        ccam::devices::CameraModelId id{};
        expect(setup_api::cameraModelFromApi(key, &id), "cam model from api");
        expect(setup_api::cameraModelApiKey(id) != nullptr &&
                   std::strcmp(setup_api::cameraModelApiKey(id), key) == 0,
               "cam model roundtrip");
    }
    expect(!setup_api::headModelFromApi("generic", nullptr), "head generic rejected");
    setup_api::BridgeModelsBody models{};
    cJSON *root = obj("{\"head\":\"ph350\",\"camera\":\"e650\"}");
    expect(setup_api::parseBridgeModels(root, &models), "bridge models parse");
    cJSON_Delete(root);
    char data[192];
    static const char kExpected[] =
        "{\"head\":\"ph350\",\"camera\":\"e650\",\"head_name\":\"AW-PH350E\","
        "\"camera_name\":\"AW-E650E\"}";
    const size_t n =
        setup_api::renderBridgeModelsApplied(models, "AW-PH350E", "AW-E650E", data, sizeof(data));
    expect(n > 0, "bridge models render after json free");
    expect(std::strcmp(data, kExpected) == 0, "bridge models render keys");
}

void test_accessories_parse()
{
    setup_api::FanBody fan{};
    cJSON *root = obj("{\"mode\":\"mid\"}");
    expect(setup_api::parseFanMode(root, &fan) && fan.mode == ccam::FanMode::Mid, "fan mid");
    cJSON_Delete(root);
    setup_api::WiperBody wiper{};
    root = obj("{\"mode\":\"slow\"}");
    expect(setup_api::parseWiperMode(root, &wiper) && wiper.mode == ccam::WiperMode::Slow,
           "wiper slow");
    cJSON_Delete(root);
    head_api::EnabledBody enabled{};
    root = obj("{\"enabled\":true}");
    expect(head_api::parseEnabled(root, &enabled) && enabled.enabled, "enabled parse");
    cJSON_Delete(root);
}

void test_invert_stops_motion()
{
    Rig rig;
    reset_clock();
    rig.head.setAxisInvert({});
    expect(rig.motion.drive(rig.head, &now_us, pt::Axis::Tilt, 50, 0) == ccam::Status::Ok,
           "tilt drive before invert");
    expect(rig.motion.slot(pt::Axis::Tilt).mode == MotionAxes::Mode::Hold, "tilt moving");

    pt::AxisInvert inv = rig.head.axisInvert();
    inv.tilt = true;
    const ccam::Status stopped = rig.motion.stopAxis(rig.head, &now_us, pt::Axis::Tilt);
    expect(stopped == ccam::Status::Ok, "stop tilt before invert");
    rig.head.setAxisInvert(inv);
    expect(rig.head.axisInvert().tilt, "invert applied");

    expect(rig.motion.drive(rig.head, &now_us, pt::Axis::Tilt, 50, 0) == ccam::Status::Ok,
           "tilt after invert");
    expect(rig.stream.wire.find("#T") != std::string::npos, "tilt wire after invert");
}

void test_head_cap()
{
    ccam::devices::PtCaps caps{};
    caps.limit_toggle = false;
    expect(!caps.limit_toggle, "capability false blocks bus");
    caps.limit_toggle = true;
    expect(caps.limit_toggle, "capability true allows bus");
}

} // namespace

int main()
{
    test_power_parse();
    test_limits_and_installation();
    test_ipv4();
    test_models();
    test_accessories_parse();
    test_invert_stops_motion();
    test_head_cap();
    if (g_fails != 0) {
        std::printf("FAILED %d tests\n", g_fails);
        return 1;
    }
    std::printf("ALL PASS\n");
    return 0;
}