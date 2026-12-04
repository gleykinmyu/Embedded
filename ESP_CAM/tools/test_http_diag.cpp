/**
 * Host tests: diagnostics core, velocity filter, fault cache, catalog validation.
 */

#include "http_camera_core.hpp"
#include "http_diag_core.hpp"
#include "http_json.h"
#include "transport/transport.hpp"
#include "transport/types.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

int g_fails = 0;

void expect(bool cond, const char *name)
{
    if (!cond) {
        printf("FAIL %s\n", name);
        ++g_fails;
    }
}

void expect_blocked(const char *cmd, const char *payload, const char *name)
{
    expect(diag_api::isBlockedVelocityHeadFrame(cmd, payload), name);
}

void expect_allowed(const char *cmd, const char *payload, const char *name)
{
    expect(!diag_api::isBlockedVelocityHeadFrame(cmd, payload), name);
}

cJSON *parse(const char *json)
{
    return json ? cJSON_Parse(json) : nullptr;
}

void write_host_sample(const char *operation_id, const char *variant, const char *data_json)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::path("build") / "host" / "samples";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path file = dir / (std::string(operation_id) + "__" + variant + ".json");
    std::ofstream out(file, std::ios::binary);
    if (!out) {
        printf("FAIL sample write %s\n", file.string().c_str());
        ++g_fails;
        return;
    }
    out << "{\"ok\":true,\"data\":" << data_json << "}";
}

bool source_has(const char *path, const char *needle)
{
    std::ifstream in(path);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text.find(needle) != std::string::npos;
}

} // namespace

int main()
{
    expect_blocked("P", nullptr, "block P");
    expect_blocked("p", nullptr, "block p");
    expect_blocked("P50", nullptr, "block P50");
    expect_blocked("p50", nullptr, "block p50");
    expect_blocked("#P50", nullptr, "block #P50");
    expect_blocked("PTS", nullptr, "block PTS");
    expect_blocked("PTS5050", nullptr, "block PTS5050");
    expect_blocked("pts", nullptr, "block pts");
    expect_blocked("RO", nullptr, "block RO");
    expect_blocked("RO50", nullptr, "block RO50");
    expect_blocked("T", nullptr, "block T");
    expect_blocked("T99", nullptr, "block T99");
    expect_blocked("Z", nullptr, "block Z");
    expect_blocked("Z01", nullptr, "block Z01");
    expect_blocked("F", nullptr, "block F");
    expect_blocked("F50", nullptr, "block F50");
    expect_blocked("I", nullptr, "block I");
    expect_blocked("I50", nullptr, "block I50");
    expect_blocked("P", "50", "block P + payload 50");

    expect_allowed("PTV", nullptr, "allow PTV");
    expect_allowed("PTD", nullptr, "allow PTD");
    expect_allowed("PST", nullptr, "allow PST");
    expect_allowed("PE00", nullptr, "allow PE00");
    expect_allowed("PTG", nullptr, "allow PTG");
    expect_allowed("APC80008000", nullptr, "allow APC80008000");
    expect_allowed("AXZ555", nullptr, "allow AXZ555");
    expect_allowed("AXI", nullptr, "allow AXI");
    expect_allowed("O1", nullptr, "allow O1");
    expect_allowed("GZ", nullptr, "allow GZ");
    expect_allowed("R01", nullptr, "allow R01 recall not RO");
    expect_allowed("M01", nullptr, "allow M01");
    expect_allowed("QSV", nullptr, "allow QSV");
    expect_allowed("L1", nullptr, "allow L1");
    expect_allowed("LC1", nullptr, "allow LC1");
    expect_allowed("INS0", nullptr, "allow INS0");
    expect_allowed("TAA1", nullptr, "allow TAA1");
    expect_allowed("RER", nullptr, "allow RER");

    expect(source_has("src/cli_eth01.cpp", "isBlockedVelocityHeadFrame") &&
               source_has("src/cli_eth01.cpp", "payload"),
           "cli passes cmd+payload to filter");
    expect(!source_has("src/http_status.cpp", "/api/ptz") &&
               !source_has("src/http_status.cpp", "isBlockedVelocityHeadFrame"),
           "legacy ptz route removed from http_status");
    expect(source_has("src/http_diag.cpp", "isBlockedVelocityHeadFrame"),
           "REST head raw uses shared filter");
    expect(!source_has("src/http_session.cpp", "\"applied\":true"),
           "session auth responses use delivery Ack");
    expect(!source_has("src/http_camera.cpp", "\"applied\":true") &&
               !source_has("src/http_device.cpp", "\"applied\":true") &&
               !source_has("src/http_diag.cpp", "\"applied\":true") &&
               !source_has("src/http_motion.cpp", "\"applied\":true"),
           "http handlers omit legacy applied:true bodies");
    expect_blocked("P50", nullptr, "cli-style single token P50");

    diag_api::HeadFrameBody hf{};
    expect(diag_api::parseHeadFrame(parse("{\"command\":\"O\"}"), &hf), "head frame minimal");
    expect(diag_api::parseHeadFrame(parse("{\"command\":\"P50\"}"), &hf), "parse P50 command");
    expect(diag_api::isBlockedVelocityHeadFrame(hf.command, hf.has_payload ? hf.payload : nullptr),
           "REST would block P50 body");
    expect(diag_api::parseHeadFrame(parse("{\"command\":\"P\",\"payload\":\"50\"}"), &hf) && hf.has_payload,
           "parse P split");
    expect(diag_api::isBlockedVelocityHeadFrame(hf.command, hf.payload), "REST block P+50");

    diag_api::CameraFrameBody cf{};
    expect(diag_api::parseCameraFrame(parse("{\"command\":\"OAW\"}"), &cf), "camera frame");

    const auto parse_camera = [&](const char *json) {
        cJSON *root = parse(json);
        const bool ok = diag_api::parseCameraFrame(root, &cf);
        cJSON_Delete(root);
        return ok;
    };
    expect(!parse_camera(R"({"command":"QA"})"), "camera command rejects two characters");
    expect(!parse_camera(R"({"command":"QAW1"})"), "camera command rejects four characters");
    expect(!parse_camera(R"({"command":"Q:D"})"), "camera command rejects separator");
    expect(parse_camera(R"({"command":"QAW","await_reply":false})") && !cf.await_reply && !cf.has_payload,
           "camera no-data trigger preserves await_reply false");
    expect(parse_camera(R"({"command":"OAW","payload":"01","await_reply":false})") &&
               !cf.await_reply && cf.has_payload && std::strcmp(cf.payload, "01") == 0,
           "camera acknowledged write preserves payload with await_reply false");

    expect(diag_api::validHeadRawFrame("A123456789012345", nullptr), "head accepts 16 character command");
    expect(!diag_api::validHeadRawFrame("A1234567890123456", nullptr), "head rejects 17 character command");
    expect(!diag_api::validHeadRawFrame("O", "1\r#P99"), "head rejects embedded frame delimiter");
    expect(!diag_api::validHeadRawFrame("O", "1:2"), "head rejects injected separator");
    expect(!diag_api::validHeadRawFrame("O", "1234567890123456789012345"), "head rejects oversized payload");

    pt::Exposure ex{10, 20, 3};
    char buf[80];
    expect(diag_api::renderExposure(ex, buf, sizeof(buf)) > 0, "exposure json");
    write_host_sample("getExposureReading", "fixture", buf);

    expect(diag_api::renderFault(0x12, buf, sizeof(buf)) > 0, "fault json");
    write_host_sample("getHeadFault", "fixture", buf);

    expect(diag_api::renderLanding(ccam::LandingMode::Soft, buf, sizeof(buf)) > 0, "landing json");
    write_host_sample("getLandingMode", "soft", buf);

    expect(diag_api::renderVersion("AW-PH350", buf, sizeof(buf)) > 0, "head version json");
    write_host_sample("getHeadVersion", "fixture", buf);

    const char control_text[] = {'"', '\\', '\b', '\f', '\r', '\n', '\t', '\x01', '\0'};
    expect(diag_api::renderVersion(control_text, buf, sizeof(buf)) > 0, "version escapes controls");
    cJSON *version = parse(buf);
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(version, "version");
    expect(cJSON_IsString(value) && std::strcmp(value->valuestring, control_text) == 0,
           "version preserves escaped bytes");
    cJSON_Delete(version);

    diag_api::FrameResult reply{};
    std::strcpy(reply.reply, control_text);
    expect(diag_api::renderFrameReply(reply, buf, sizeof(buf)) > 0, "frame escapes controls");
    cJSON *frame = parse(buf);
    value = cJSON_GetObjectItemCaseSensitive(frame, "reply");
    expect(cJSON_IsString(value) && std::strcmp(value->valuestring, control_text) == 0,
           "frame preserves escaped bytes");
    cJSON_Delete(frame);
    expect(diag_api::renderVersion("long version", buf, 18) == 0 &&
               diag_api::renderFrameReply(reply, buf, 18) == 0,
           "diagnostic renderers reject undersized buffers");

    expect(diag_api::renderStatusByte(0x55, buf, sizeof(buf)) > 0, "status byte json");
    write_host_sample("getHeaterStatus", "fixture", buf);
    write_host_sample("getDefrosterStatus", "fixture", buf);

    expect(diag_api::renderProtocolAccess(diag_api::ProtocolAccessMode::All, buf, sizeof(buf)) > 0, "protocol json");
    char raw_json[diag_api::kFrameReplyJsonCapacity];
    diag_api::FrameResult camera_reply{};
    std::memset(camera_reply.reply, '"', sizeof(camera_reply.reply) - 1);
    expect(diag_api::renderFrameReply(camera_reply, raw_json, sizeof(raw_json)) > 0,
           "frame response accommodates full camera reply with escaped quotes");
    cJSON *raw_root = parse(raw_json);
    const cJSON *raw_value = cJSON_GetObjectItemCaseSensitive(raw_root, "reply");
    expect(cJSON_IsString(raw_value) && std::strcmp(raw_value->valuestring, camera_reply.reply) == 0,
           "maximum-length camera reply round-trips");
    cJSON_Delete(raw_root);
    write_host_sample("getProtocolAccess", "all", buf);

    camera_api::ModelView view{};
    view.model = ccam::devices::CameraModelId::E650;
    view.caps = ccam::devices::camCapsFor(view.model);
    const camera_api::WriteSpec *spec = camera_api::findWrite("detail");
    camera_api::Command cmd{};
    if (spec) {
        expect(camera_api::parseWrite(*spec, parse("{\"level\":10}"), view, &cmd).ok == false, "detail 10 bad");
    }

    char cat[8192];
    expect(camera_api::renderCatalog(view.model, view.caps, cat, sizeof(cat)) > 0 &&
               std::strstr(cat, "\"detail\"") != nullptr,
           "catalog includes detail params");

    if (g_fails != 0) {
        printf("TOTAL FAILURES: %d\n", g_fails);
        return 1;
    }
    printf("PASS test_http_diag\n");
    return 0;
}