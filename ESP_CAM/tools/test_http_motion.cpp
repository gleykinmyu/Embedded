/**
 * Хост-тест REST-движения: разбор тела, порядок осей, частичный успех, допуск, stop, home,
 * снимок состояния, JSON ответов. Без esp_http_server и FreeRTOS: собираются
 * http_json.cpp, http_motion_core.cpp, motion_axes.cpp, cJSON и ccam с фейковой шиной.
 * Запуск из корня проекта: пути к исходникам для call-site проверок относительные.
 */

#include "devices/models/ph350.hpp"
#include "devices/pt_device.hpp"
#include "http_json.h"
#include "http_motion_core.hpp"
#include "motion_axes.hpp"
#include "session_end.hpp"
#include "transport/transport.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {

using motion_api::AxisState;
using motion_api::MotionCommand;
using motion_api::MotionOutcome;
using motion_api::Refusal;

int g_fails = 0;
uint32_t g_ms = 0;
int64_t g_us = 0;

void expect(bool cond, const char *name)
{
    if (!cond) {
        std::printf("FAIL %s\n", name);
        ++g_fails;
    } else {
        std::printf("PASS %s\n", name);
    }
}

uint32_t now_ms() { return g_ms; }
int64_t now_us() { return g_us; }

class DepthLock final : public BIF::ILockable {
protected:
    void lock() override {}
    void unlock() override {}
};

/** Фейковая шина RS-422: копит переданные байты, отдельные записи можно ронять. */
class WireStream final : public BIF::IByteStream {
public:
    std::string wire;
    int writes{0};
    int fail_write_on{0};    /* только эта запись (по счёту writes) */
    int fail_write_after{0}; /* эта и все следующие */

    size_t write(const uint8_t *data, size_t size) override
    {
        ++writes;
        const bool fail = (fail_write_on > 0 && writes == fail_write_on) ||
                          (fail_write_after > 0 && writes >= fail_write_after);
        if (fail) {
            g_ms += 200;
            return 0;
        }
        wire.append(reinterpret_cast<const char *>(data), size);
        return size;
    }
    /* Ответов нет; время идёт, чтобы transact() закончился таймаутом. */
    size_t read(uint8_t *, size_t) override
    {
        g_ms += 5;
        return 0;
    }
    size_t available() const override
    {
        g_ms += 5;
        return 0;
    }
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

    ccam::Status drive(pt::Axis axis, int8_t speed, int64_t lease_us)
    {
        return motion.drive(head, &now_us, axis, speed, lease_us);
    }
    MotionOutcome apply(const MotionCommand &cmd)
    {
        return motion_api::applyMotion(
            cmd, [&](pt::Axis axis, int8_t speed, int64_t lease_us) { return drive(axis, speed, lease_us); });
    }
};

void reset_clock()
{
    g_ms = 0;
    g_us = 1000000;
}

/* ---- разбор тела ---- */

struct Parsed {
    bool body_ok{false};
    bool cmd_ok{false};
    MotionCommand cmd{};
    std::string why;
};

Parsed parse_move(const char *text)
{
    Parsed out;
    cJSON *root = nullptr;
    char why[48] = {};
    out.body_ok = http_parse_object(text, std::strlen(text), &root, why, sizeof(why));
    out.why = why;
    if (out.body_ok) {
        out.cmd_ok = motion_api::parseMotionCommand(root, &out.cmd);
    }
    cJSON_Delete(root);
    return out;
}

bool move_ok(const char *text)
{
    const Parsed p = parse_move(text);
    return p.body_ok && p.cmd_ok;
}

/** Тело отвергается до любой команды: либо на разборе, либо на проверке полей. */
bool move_bad(const char *text)
{
    return !move_ok(text);
}

bool rate_of(const char *text, uint8_t *out)
{
    cJSON *root = nullptr;
    char why[48] = {};
    bool ok = http_parse_object(text, std::strlen(text), &root, why, sizeof(why));
    ok = ok && motion_api::parseRate(root, out);
    cJSON_Delete(root);
    return ok;
}

void test_parse_valid()
{
    Parsed p = parse_move("{\"pan\":75,\"tilt\":-20}");
    expect(p.body_ok && p.cmd_ok, "move: pan and tilt are accepted");
    expect(p.cmd.present[0] && p.cmd.speed[0] == 75 && p.cmd.present[1] && p.cmd.speed[1] == -20,
           "move: values are kept per axis");
    expect(!p.cmd.present[2] && !p.cmd.present[3], "move: omitted axes stay absent");

    p = parse_move("{\"focus\":-100,\"zoom\":100,\"tilt\":0,\"pan\":-1}");
    expect(p.cmd_ok && p.cmd.speed[3] == -100 && p.cmd.speed[2] == 100 && p.cmd.speed[1] == 0 &&
               p.cmd.speed[0] == -1,
           "move: all four axes in any key order, -100/100/0 are in range");
    expect(move_ok("{\"pan\":0}"), "move: a lone zero is a valid stop");
    expect(move_ok("{\"zoom\":1}") && move_ok("{\"focus\":-100}"), "move: a single axis is enough");
    expect(move_ok(" {\"pan\" : 5 } \n"), "move: spaces around the object are fine");
    expect(move_ok("{\"pan\":1e2}") && parse_move("{\"pan\":1e2}").cmd.speed[0] == 100,
           "move: 1e2 is the integer 100");
    expect(move_ok("{\"pan\":15.0}") && move_ok("{\"pan\":-0}"), "move: 15.0 and -0 are integers");
}

void test_parse_invalid()
{
    expect(move_bad("{}"), "move: empty object has no axis");
    expect(move_bad("{\"rate\":50}"), "move: rate is not a motion key");
    expect(move_bad("{\"pan\":10,\"rate\":50}"), "move: unknown key next to a valid axis");
    expect(move_bad("{\"pan\":10,\"extra\":1}"), "move: unknown key rejects the whole body");
    expect(move_bad("{\"Pan\":10}") && move_bad("{\"iris\":10}") && move_bad("{\"roll\":10}"),
           "move: case and untracked axes are unknown");

    expect(move_bad("{\"pan\":1.5}"), "move: 1.5 is not an integer");
    expect(move_bad("{\"pan\":100.5}") && move_bad("{\"pan\":-0.1}") && move_bad("{\"pan\":1e-1}"),
           "move: fractions are rejected");
    expect(move_bad("{\"pan\":1e3}") && move_bad("{\"pan\":1e100}"), "move: large exponents are out of range");
    expect(move_bad("{\"pan\":-101}") && move_bad("{\"pan\":101}"), "move: -101 and 101 are out of range");
    expect(move_bad("{\"pan\":2147483648}") && move_bad("{\"pan\":-2147483649}"),
           "move: values beyond int are rejected");
    expect(move_bad("{\"pan\":true}") && move_bad("{\"pan\":false}"), "move: booleans are not numbers");
    expect(move_bad("{\"pan\":null}"), "move: null is not a number");
    expect(move_bad("{\"pan\":\"10\"}") && move_bad("{\"pan\":\"\"}"), "move: strings are not numbers");
    expect(move_bad("{\"pan\":[10]}") && move_bad("{\"pan\":{\"v\":10}}"), "move: containers are not numbers");
    expect(move_bad("{\"pan\":10,\"tilt\":200}"), "move: one bad axis rejects the others too");

    Parsed dup = parse_move("{\"pan\":1,\"pan\":2}");
    expect(!dup.body_ok && dup.why == "duplicate key", "move: duplicate key is rejected while reading");
    expect(!parse_move("[1]").body_ok && !parse_move("5").body_ok && !parse_move("null").body_ok &&
               !parse_move("\"pan\"").body_ok,
           "move: the body must be an object");
    expect(!parse_move("{\"pan\":1}x").body_ok && !parse_move("{\"pan\":1}{}").body_ok,
           "move: trailing junk is rejected");
    expect(!parse_move("{\"pan\":").body_ok && !parse_move("").body_ok, "move: broken or empty body");
    expect(!parse_move("{\"pa\\u0000n\":1}").body_ok, "move: escaped NUL is rejected");
}

void test_parse_rate()
{
    uint8_t rate = 0;
    expect(rate_of("{\"rate\":1}", &rate) && rate == 1, "rate: 1");
    expect(rate_of("{\"rate\":100}", &rate) && rate == 100, "rate: 100");
    expect(rate_of("{\"rate\":60.0}", &rate) && rate == 60, "rate: 60.0 is an integer");
    expect(!rate_of("{\"rate\":0}", &rate) && !rate_of("{\"rate\":101}", &rate) &&
               !rate_of("{\"rate\":-5}", &rate),
           "rate: out of 1..100");
    expect(!rate_of("{\"rate\":1.5}", &rate) && !rate_of("{\"rate\":\"5\"}", &rate) &&
               !rate_of("{\"rate\":true}", &rate) && !rate_of("{\"rate\":null}", &rate),
           "rate: wrong types");
    expect(!rate_of("{}", &rate), "rate: missing field");
    expect(!rate_of("{\"rate\":50,\"pan\":1}", &rate) && !rate_of("{\"speed\":50}", &rate),
           "rate: unknown keys are rejected");
    expect(!rate_of("{\"rate\":50,\"rate\":60}", &rate), "rate: duplicate key is rejected");
}

/* ---- применение осей и шина ---- */

MotionCommand make(bool pan, int8_t p, bool tilt, int8_t t, bool zoom, int8_t z, bool focus, int8_t f)
{
    MotionCommand c;
    c.present[0] = pan;
    c.speed[0] = p;
    c.present[1] = tilt;
    c.speed[1] = t;
    c.present[2] = zoom;
    c.speed[2] = z;
    c.present[3] = focus;
    c.speed[3] = f;
    return c;
}

void test_independent_speeds_and_order()
{
    reset_clock();
    Rig rig;
    /* Ключи в теле идут в другом порядке: отправка всё равно pan, tilt, zoom, focus. */
    const Parsed p = parse_move("{\"focus\":-40,\"zoom\":30,\"tilt\":-20,\"pan\":10}");
    const MotionOutcome out = rig.apply(p.cmd);
    expect(out.status == ccam::Status::Ok && out.failed == -1 && out.applied == 0x0F, "all four axes applied");
    expect(rig.stream.wire == "#P55\r#T40\r#Z65\r#F30\r", "independent speeds reach the bus as they are, in order");
    expect(rig.stream.writes == 4, "one frame per axis");
    const int64_t deadline = g_us + motion_api::kLeaseUs;
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Lease &&
               rig.motion.slot(pt::Axis::Pan).deadline_us == deadline &&
               rig.motion.slot(pt::Axis::Focus).deadline_us == deadline,
           "every non-zero axis gets the 800 ms lease");
    expect(motion_api::kLeaseMs == 800 && motion_api::kLeaseUs == 800000, "lease is one named 800 ms constant");
}

void test_omitted_axis_untouched()
{
    reset_clock();
    Rig rig;
    expect(rig.apply(make(false, 0, true, 50, false, 0, false, 0)).status == ccam::Status::Ok, "tilt armed");
    const int64_t tilt_deadline = rig.motion.slot(pt::Axis::Tilt).deadline_us;
    g_us += 300000;
    rig.stream.wire.clear();
    expect(rig.apply(make(true, 20, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "pan only");
    expect(rig.stream.wire == "#P60\r", "only the named axis is sent");
    expect(rig.motion.slot(pt::Axis::Tilt).mode == MotionAxes::Mode::Lease &&
               rig.motion.slot(pt::Axis::Tilt).deadline_us == tilt_deadline,
           "an omitted axis keeps its state and is not renewed");
    expect(rig.motion.slot(pt::Axis::Zoom).mode == MotionAxes::Mode::Idle &&
               rig.motion.slot(pt::Axis::Focus).mode == MotionAxes::Mode::Idle,
           "axes never named stay idle");
}

void test_zero_is_explicit_stop()
{
    motion_api::MotionCommand command;
    command.present[0] = true;
    expect(!motion_api::startsMotion(command), "only zero speeds are explicit stops");
    command.present[1] = true;
    command.speed[1] = -1;
    expect(motion_api::startsMotion(command), "a mixed request uses the motion admission");

    reset_clock();
    Rig rig;
    expect(rig.apply(make(true, 50, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "pan lease");
    rig.stream.wire.clear();
    const MotionOutcome out = rig.apply(make(true, 0, false, 0, false, 0, false, 0));
    expect(out.status == ccam::Status::Ok && out.applied == 0x01, "zero is accepted as a stop");
    expect(rig.stream.wire == "#P50\r", "zero sends an explicit STOP frame");
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Idle &&
               rig.motion.slot(pt::Axis::Pan).deadline_us == 0,
           "stop clears the deadline");

    rig.stream.wire.clear();
    expect(rig.apply(make(false, 0, true, 0, false, 0, false, 0)).status == ccam::Status::Ok, "stop of an idle axis");
    expect(rig.stream.wire == "#T50\r", "an idle axis is stopped too, not skipped");

    rig.stream.wire.clear();
    expect(rig.apply(make(true, 30, true, 0, true, -30, false, 0)).status == ccam::Status::Ok, "mixed move and stop");
    expect(rig.stream.wire == "#P65\r#T50\r#Z35\r", "stop keeps its place in the axis order");
}

void test_lease_expiry_sends_stop()
{
    reset_clock();
    Rig rig;
    expect(rig.apply(make(true, 100, false, 0, true, -100, false, 0)).status == ccam::Status::Ok, "armed");
    const int64_t deadline = rig.motion.slot(pt::Axis::Pan).deadline_us;
    rig.stream.wire.clear();
    g_us = deadline - 1;
    rig.motion.expire(rig.head, &now_us);
    expect(rig.stream.wire.empty(), "no stop before 800 ms");
    g_us = deadline;
    rig.motion.expire(rig.head, &now_us);
    expect(rig.stream.wire == "#P50\r#Z50\r", "stop for every axis whose lease ran out");
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Idle, "expired axis is idle");

    reset_clock();
    Rig renew;
    expect(renew.apply(make(true, 40, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "first");
    g_us += 250000;
    expect(renew.apply(make(true, 40, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "repeat after 250 ms");
    expect(renew.motion.slot(pt::Axis::Pan).deadline_us == g_us + motion_api::kLeaseUs, "repeat renews the lease");
    g_us += 700000;
    renew.stream.wire.clear();
    renew.motion.expire(renew.head, &now_us);
    expect(renew.stream.wire.empty(), "a renewed lease is still alive after 700 ms");
}

void test_inversion_once()
{
    reset_clock();
    Rig rig;
    pt::AxisInvert inv{};
    inv.pan = true;
    rig.head.setAxisInvert(inv);
    expect(rig.apply(make(true, 75, true, 75, false, 0, false, 0)).status == ccam::Status::Ok, "inverted pan");
    /* pan 75 -> -75 -> 13; tilt без инверсии 75 -> 87. Двойная инверсия дала бы #P87. */
    expect(rig.stream.wire == "#P13\r#T87\r", "the driver inverts exactly once, HTTP does not");
    rig.stream.wire.clear();
    expect(rig.apply(make(true, 0, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "stop on inverted pan");
    expect(rig.stream.wire == "#P50\r", "zero stays zero under inversion");
}

void test_partial_failure()
{
    reset_clock();
    Rig rig;
    rig.stream.fail_write_on = 2; /* tilt */
    const MotionOutcome out = rig.apply(make(true, 10, true, 10, true, 10, true, 10));
    expect(out.status == ccam::Status::Io, "the failed axis reports the device error");
    expect(out.failed == 1 && out.applied == 0x01, "applied=[pan], failed=tilt");
    expect(rig.stream.writes == 2, "zoom and focus are never sent");
    expect(rig.stream.wire == "#P55\r", "only pan reached the bus");
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Lease, "no rollback: pan keeps its lease");
    expect(rig.motion.slot(pt::Axis::Tilt).mode == MotionAxes::Mode::StopPending, "the failed axis retries STOP");
    expect(rig.motion.slot(pt::Axis::Zoom).mode == MotionAxes::Mode::Idle &&
               rig.motion.slot(pt::Axis::Focus).mode == MotionAxes::Mode::Idle,
           "later axes stay untouched");

    char details[96];
    expect(motion_api::renderMotionDetails(out, details, sizeof(details)) > 0 &&
               std::string(details) == "{\"applied_axes\":[\"pan\"],\"failed_axis\":\"tilt\"}",
           "details name applied_axes and failed_axis");

    const motion_api::MotionView view = motion_api::snapshotOf(rig.motion);
    expect(view.axes[0] == AxisState::Moving && view.axes[1] == AxisState::StopPending &&
               view.axes[2] == AxisState::Idle && !view.stop_failed,
           "status shows pan moving and tilt stop_pending, no global barrier");

    reset_clock();
    Rig first;
    first.stream.fail_write_on = 1;
    const MotionOutcome none = first.apply(make(true, 10, true, 10, false, 0, false, 0));
    expect(none.failed == 0 && none.applied == 0, "failure on the first axis applies nothing");
    expect(first.stream.writes == 1, "nothing is sent after the first failure");
    expect(motion_api::renderMotionDetails(none, details, sizeof(details)) > 0 &&
               std::string(details) == "{\"applied_axes\":[],\"failed_axis\":\"pan\"}",
           "details with an empty applied list");

    reset_clock();
    Rig stop_fail;
    expect(stop_fail.apply(make(true, 10, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "armed");
    stop_fail.stream.fail_write_on = stop_fail.stream.writes + 2; /* STOP tilt: pan(1) ok, tilt fails */
    const MotionOutcome stop_out = stop_fail.apply(make(true, 0, true, 0, true, 0, false, 0));
    expect(stop_out.failed == 1 && stop_out.applied == 0x01, "a failed explicit stop is reported like a speed");
    expect(motion_api::axisStateOf(stop_fail.motion.slot(pt::Axis::Tilt).mode) == AxisState::StopPending,
           "the failed explicit stop keeps retrying");
}

/* ---- допуск ---- */

motion_api::GateVerdict admit(Rig &rig, SessionEndFlag &ends, bool ota, bool admit_ok, int &halts,
                              ccam::Status *halt_status = nullptr)
{
    ccam::Status detail = ccam::Status::Ok;
    const MotionGateResult result = gateMotion(
        ota, rig.motion.globalStopOpen(), [&] { return ends.take(); },
        [&] {
            ++halts;
            const ccam::Status st = rig.motion.haltTracked(rig.head, &now_us);
            if (halt_status) {
                *halt_status = st;
            }
            return st;
        },
        [&] { return ends.isPending(); }, [&] { return admit_ok; });
    detail = result.stop_status;
    return motion_api::verdictOfGate(result.gate, detail);
}

void test_gate_refusals_touch_no_bus()
{
    reset_clock();
    Rig rig;
    SessionEndFlag ends;
    int halts = 0;

    auto ota = admit(rig, ends, true, true, halts);
    expect(ota.kind == Refusal::OtaBusy, "ota -> ota_busy");
    expect(rig.stream.writes == 0 && halts == 0, "ota sends no byte");

    ends.note();
    ota = admit(rig, ends, true, true, halts);
    expect(ota.kind == Refusal::OtaBusy && ends.isPending() && rig.stream.writes == 0,
           "ota keeps the pending session end and stays silent");
    (void)ends.take();

    /* Барьер: общий STOP не дошёл до tilt. */
    rig.stream.fail_write_on = 2;
    expect(rig.motion.haltTracked(rig.head, &now_us) == ccam::Status::Io, "barrier is armed");
    expect(rig.motion.globalStopOpen(), "global stop is open");
    rig.stream.fail_write_on = 0;
    const int before = rig.stream.writes;
    const std::string wire = rig.stream.wire;
    const auto barrier = admit(rig, ends, false, true, halts);
    expect(barrier.kind == Refusal::Device && barrier.status == ccam::Status::Io, "barrier -> device_io (503)");
    expect(rig.stream.writes == before && rig.stream.wire == wire, "the barrier refusal sends no byte");

    /* Даже если вызвать применение в обход допуска, ядро MotionAxes не пустит скорость. */
    const MotionOutcome bypass = rig.apply(make(true, 50, false, 0, false, 0, false, 0));
    expect(bypass.status == ccam::Status::Io && bypass.applied == 0 && rig.stream.writes == before,
           "velocity under the open barrier is refused by MotionAxes with no byte");
    /* Нулевая скорость остаётся явным STOP и проходит. */
    expect(rig.apply(make(false, 0, true, 0, false, 0, false, 0)).status == ccam::Status::Ok &&
               !rig.motion.globalStopOpen(),
           "an explicit stop of the pending axis closes the barrier");
}

void test_gate_verdict_table()
{
    using motion_api::verdictOfGate;
    auto v = verdictOfGate(MotionGate::Proceed, ccam::Status::Ok);
    expect(v.kind == Refusal::None, "proceed passes");
    v = verdictOfGate(MotionGate::OtaBusy, ccam::Status::Ok);
    expect(v.kind == Refusal::OtaBusy, "ota -> ota_busy 503");
    v = verdictOfGate(MotionGate::Denied, ccam::Status::Ok);
    expect(v.kind == Refusal::Unauthorized, "denied -> unauthorized 401");
    v = verdictOfGate(MotionGate::HaltOpen, ccam::Status::Ok);
    expect(v.kind == Refusal::Device && v.status == ccam::Status::Io, "halt open -> device_io 503");
    v = verdictOfGate(MotionGate::Superseded, ccam::Status::Ok);
    expect(v.kind == Refusal::Device && v.status == ccam::Status::Io, "superseded -> device_io 503");
    v = verdictOfGate(MotionGate::StopFailed, ccam::Status::Timeout);
    expect(v.kind == Refusal::Device && v.status == ccam::Status::Timeout, "stop failed keeps the device code");
    v = verdictOfGate(MotionGate::StopFailed, ccam::Status::Ok);
    expect(v.kind == Refusal::Device && v.status == ccam::Status::Io, "stop failed without a code is device_io");
}

void test_gate_session_end_stop_failure()
{
    reset_clock();
    Rig rig;
    SessionEndFlag ends;
    int halts = 0;
    expect(rig.apply(make(true, 50, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "armed");
    ends.note();
    rig.stream.fail_write_on = rig.stream.writes + 1;
    const auto v = admit(rig, ends, false, true, halts);
    expect(v.kind == Refusal::Device && v.status == ccam::Status::Io, "end stop failed -> device error");
    expect(halts == 1, "one halt for the pending end");
    expect(rig.motion.globalStopOpen(), "the failed end-stop arms the barrier");
}

/* ---- stop ---- */

void test_stop_clears_barrier()
{
    reset_clock();
    Rig rig;
    SessionEndFlag ends;
    int halts = 0;
    expect(rig.apply(make(true, 50, true, 50, false, 0, false, 0)).status == ccam::Status::Ok, "armed");
    rig.stream.fail_write_on = rig.stream.writes + 2;
    expect(rig.motion.haltTracked(rig.head, &now_us) == ccam::Status::Io, "barrier armed");
    expect(motion_api::snapshotOf(rig.motion).stop_failed, "status shows stop_failed");
    rig.stream.fail_write_on = 0;
    rig.stream.wire.clear();

    expect(admit(rig, ends, false, true, halts).kind == Refusal::Device, "movement is refused under the barrier");
    int takes = 0;
    int stops = 0;
    const motion_api::StopOutcome out = motion_api::runStop(
        false, [&] { ++takes; return ends.take(); },
        [&] { ++stops; return rig.motion.haltTracked(rig.head, &now_us); });
    expect(!out.ota_busy && out.status == ccam::Status::Ok, "stop passes under the barrier");
    expect(stops == 1 && takes == 1, "one halt and one end-take");
    expect(rig.stream.wire == "#P50\r#T50\r#Z50\r#F50\r", "all four axes get a STOP frame");
    expect(!rig.motion.globalStopOpen() && !motion_api::snapshotOf(rig.motion).stop_failed,
           "a successful stop lifts the barrier");
    const motion_api::MotionView view = motion_api::snapshotOf(rig.motion);
    expect(view.axes[0] == AxisState::Idle && view.axes[1] == AxisState::Idle, "axes are idle after stop");
    expect(admit(rig, ends, false, true, halts).kind == Refusal::None, "movement is admitted again");
}

void test_stop_failure_arms_barrier()
{
    reset_clock();
    Rig rig;
    rig.stream.fail_write_on = 3; /* zoom */
    const motion_api::StopOutcome out = motion_api::runStop(
        false, [] { return false; }, [&] { return rig.motion.haltTracked(rig.head, &now_us); });
    expect(out.status == ccam::Status::Io && !out.ota_busy, "stop failure returns the device code");
    expect(rig.motion.globalStopOpen(), "failed stop arms the barrier");
    const motion_api::MotionView view = motion_api::snapshotOf(rig.motion);
    expect(view.stop_failed && view.axes[2] == AxisState::StopPending && view.axes[3] == AxisState::Idle,
           "status shows stop_failed and the failed axis as stop_pending");
    expect(rig.stream.wire == "#P50\r#T50\r#F50\r", "the other axes were still stopped");
}

void test_stop_during_ota_is_silent()
{
    reset_clock();
    Rig rig;
    int takes = 0;
    int stops = 0;
    const motion_api::StopOutcome out = motion_api::runStop(
        true, [&] { ++takes; return true; }, [&] { ++stops; return ccam::Status::Ok; });
    expect(out.ota_busy && takes == 0 && stops == 0, "ota: no end-take and no halt");
    expect(rig.stream.writes == 0, "ota: the bus stays silent");
}

void test_stop_consumes_session_end_once()
{
    reset_clock();
    Rig rig;
    SessionEndFlag ends;
    int halts = 0;
    expect(rig.apply(make(true, 50, false, 0, false, 0, false, 0)).status == ccam::Status::Ok, "armed");
    ends.note();
    rig.stream.wire.clear();
    const motion_api::StopOutcome out = motion_api::runStop(
        false, [&] { return ends.take(); }, [&] { return rig.motion.haltTracked(rig.head, &now_us); });
    expect(out.status == ccam::Status::Ok && !ends.isPending(), "stop serves the pending end");
    expect(rig.stream.wire == "#P50\r#T50\r#Z50\r#F50\r", "one stop of four axes");
    /* Сторож (проход каждые 100 мс) больше не найдёт конца: второго шторма нет. */
    const auto watchdog = admit(rig, ends, false, true, halts);
    expect(watchdog.kind == Refusal::None && halts == 0, "the watchdog pass does not stop again");
    expect(rig.stream.wire == "#P50\r#T50\r#Z50\r#F50\r", "no second STOP storm");

    /* Конец, пришедший во время STOP, остаётся для сторожа. */
    reset_clock();
    Rig rig2;
    SessionEndFlag ends2;
    int halts2 = 0;
    const motion_api::StopOutcome racing = motion_api::runStop(
        false, [&] { return ends2.take(); },
        [&] {
            ends2.note();
            return rig2.motion.haltTracked(rig2.head, &now_us);
        });
    expect(racing.status == ccam::Status::Ok && ends2.isPending(), "an end raised during STOP stays pending");
    expect(admit(rig2, ends2, false, true, halts2).kind == Refusal::None && halts2 == 1,
           "the watchdog serves the newer end once");
}

/* ---- home ---- */

void test_home_sequence()
{
    reset_clock();
    Rig rig;
    expect(rig.apply(make(true, 50, false, 0, true, 50, false, 0)).status == ccam::Status::Ok, "armed");
    rig.stream.wire.clear();
    const motion_api::HomeResult home = motion_api::homeSequence(rig.motion, rig.head, &now_us);
    expect(home.status == ccam::Status::Ok, "home succeeds");
    expect(home.delivery == motion_api::Delivery::Transmitted, "home is transmitted, not acknowledged");
    expect(rig.stream.wire.compare(0, 20, "#P50\r#T50\r#Z50\r#F50\r") == 0, "velocity holds are stopped first");
    expect(rig.stream.wire.compare(20, 5, "#R01\r") == 0, "then the head goes home (PH350 preset)");
    expect(home.latest == 0, "an unanswered latest-preset query leaves latest unknown");
    expect(rig.motion.slot(pt::Axis::Pan).mode == MotionAxes::Mode::Idle &&
               rig.motion.slot(pt::Axis::Zoom).mode == MotionAxes::Mode::Idle,
           "holds are cancelled");

    reset_clock();
    Rig failing;
    failing.stream.fail_write_on = 2;
    const motion_api::HomeResult bad = motion_api::homeSequence(failing.motion, failing.head, &now_us);
    expect(bad.status == ccam::Status::Io, "failed stop is the home error");
    expect(failing.stream.wire.find("#R01") == std::string::npos, "home is not sent after a failed stop");
    expect(failing.motion.globalStopOpen(), "failed stop before home arms the barrier");

    expect(std::string(motion_api::deliveryName(motion_api::Delivery::Transmitted)) == "transmitted" &&
               std::string(motion_api::deliveryName(motion_api::Delivery::Acknowledged)) == "acknowledged",
           "delivery names");
}

/* ---- снимок состояния ---- */

void test_snapshot()
{
    reset_clock();
    Rig rig;
    motion_api::MotionView v = motion_api::snapshotOf(rig.motion);
    expect(v.axes[0] == AxisState::Idle && v.axes[1] == AxisState::Idle && v.axes[2] == AxisState::Idle &&
               v.axes[3] == AxisState::Idle && !v.stop_failed,
           "fresh snapshot is idle");
    expect(rig.drive(pt::Axis::Pan, 10, 0) == ccam::Status::Ok, "hold");
    expect(rig.drive(pt::Axis::Tilt, 10, motion_api::kLeaseUs) == ccam::Status::Ok, "lease");
    v = motion_api::snapshotOf(rig.motion);
    expect(v.axes[0] == AxisState::Moving && v.axes[1] == AxisState::Moving, "hold and lease are moving");
    g_us += motion_api::kLeaseUs;
    rig.motion.expire(rig.head, &now_us);
    v = motion_api::snapshotOf(rig.motion);
    expect(v.axes[1] == AxisState::Idle && v.axes[0] == AxisState::Moving, "expiry returns the leased axis to idle");
    expect(std::string(motion_api::axisStateName(AxisState::Idle)) == "idle" &&
               std::string(motion_api::axisStateName(AxisState::Moving)) == "moving" &&
               std::string(motion_api::axisStateName(AxisState::StopPending)) == "stop_pending",
           "state names follow AxisCommandState");
    expect(motion_api::axisStateOf(MotionAxes::Mode::StopPending) == AxisState::StopPending, "stop pending maps");
}

/* ---- JSON ответов ---- */

bool valid_json(const char *text)
{
    cJSON *root = nullptr;
    const bool ok = http_parse_object(text, std::strlen(text), &root, nullptr, 0);
    cJSON_Delete(root);
    return ok;
}

void test_render()
{
    char buf[200];
    MotionCommand cmd = make(true, 75, true, -20, false, 0, false, 0);
    expect(motion_api::renderMotionAccepted(cmd, buf, sizeof(buf)) > 0 &&
               std::string(buf) == "{\"axes\":{\"pan\":75,\"tilt\":-20},\"lease_ms\":800,\"delivery\":\"transmitted\"}",
           "MotionAccepted echoes the named axes");
    cmd = make(false, 0, false, 0, false, 0, true, 0);
    expect(motion_api::renderMotionAccepted(cmd, buf, sizeof(buf)) > 0 &&
               std::string(buf) == "{\"axes\":{\"focus\":0},\"lease_ms\":800,\"delivery\":\"transmitted\"}",
           "a zero speed is echoed");
    cmd = make(true, -100, true, -100, true, -100, true, -100);
    expect(motion_api::renderMotionAccepted(cmd, buf, sizeof(buf)) > 0 && valid_json(buf), "widest MotionAccepted fits and parses");
    char tiny[10];
    expect(motion_api::renderMotionAccepted(cmd, tiny, sizeof(tiny)) == 0, "a small buffer is reported");

    expect(motion_api::renderStopAccepted(buf, sizeof(buf)) > 0 &&
               std::string(buf) ==
                   "{\"axes\":[\"pan\",\"tilt\",\"zoom\",\"focus\"],\"delivery\":\"transmitted\"}",
           "StopAccepted lists the four axes");
    expect(motion_api::renderAck(motion_api::Delivery::Transmitted, buf, sizeof(buf)) > 0 &&
               std::string(buf) == "{\"delivery\":\"transmitted\"}",
           "Ack carries delivery");
    expect(motion_api::renderRate(60, buf, sizeof(buf)) > 0 && std::string(buf) == "{\"rate\":60}", "RateSetting");
    MotionOutcome out;
    out.status = ccam::Status::Timeout;
    out.applied = 0x07;
    out.failed = 3;
    expect(motion_api::renderMotionDetails(out, buf, sizeof(buf)) > 0 && valid_json(buf) &&
               std::string(buf) == "{\"applied_axes\":[\"pan\",\"tilt\",\"zoom\"],\"failed_axis\":\"focus\"}",
           "ErrorDetails for a failure on the last axis");
}

/* ---- проверки исходников: те же инварианты на REST-точках входа ---- */

std::string read_file(const char *path)
{
    std::ifstream in(path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

std::string section(const std::string &text, const char *from, const char *to)
{
    const size_t a = text.find(from);
    if (a == std::string::npos) {
        return std::string();
    }
    const size_t b = to ? text.find(to, a + 1) : std::string::npos;
    return text.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

void test_lifecycle_call_sites()
{
    const std::string ota = section(read_file("src/ota_espota.cpp"), "void handle_invite", "void ota_task");
    const auto auth = ota.find("if (!auth_ok");
    const auto halt = ota.find("!g_halt(");
    const auto flash = ota.find("run_flash(");
    expect(auth < halt && halt < flash, "OTA authorizes before requiring STOP and flashing");

    const std::string ctrl = read_file("src/ph350_ctrl.cpp");
    const std::string boot = section(ctrl, "bool Ph350Ctrl::begin", "void Ph350Ctrl::loadSettings");
    expect(boot.find("loadSettings();") < boot.find("haltMotion()") &&
               boot.find("haltMotion()") < boot.find("startHealthTask();"),
           "boot selects the model and transmits STOP before starting polling");
    const std::string network = section(read_file("src/http_setup.cpp"), "esp_err_t http_put_network", nullptr);
    const auto reserve = network.find("maintenanceBegin()");
    const auto stop = network.find("ctrl->haltMotion()");
    const auto failed_stop = network.find("return http_send_device_failure(req, stop");
    const auto persist = network.find(".configure(");
    const auto timer = network.find("esp_timer_start_once(");
    const auto accepted = network.find("return http_finish_ok(");
    expect(reserve < stop && stop < failed_stop && failed_stop < persist &&
               persist < timer && timer < accepted,
           "network reboot refuses failed STOP before saving and arming the timer");

    const std::string startup = read_file("src/main_eth01.cpp");
    expect(startup.find("pt.begin()") < startup.find("static HttpStatus") &&
               startup.find("static HttpStatus") < startup.find("eth.begin("),
           "boot establishes STOP before starting watchdog and opening HTTP");
    const std::string drive = section(ctrl, "Ph350Ctrl::driveAxis", "Ph350Ctrl::stopAxis");
    expect(drive.find("session_watch_ready_ && !otaIsBusy()") != std::string::npos,
           "velocity requires a successfully created session watchdog");
}

void test_call_sites()
{
    const std::string rest = read_file("src/http_motion.cpp");
    expect(!rest.empty(), "src/http_motion.cpp is readable (run from the project root)");
    const std::string move = section(rest, "esp_err_t http_motion_move", "esp_err_t http_motion_stop");
    const std::string stop = section(rest, "esp_err_t http_motion_stop", "esp_err_t http_motion_home");
    const std::string home = section(rest, "esp_err_t http_motion_home", "esp_err_t http_motion_rate");
    const std::string rate = section(rest, "esp_err_t http_motion_rate", nullptr);

    expect(move.find("admitMotion") != std::string::npos && move.find("applyMotion") != std::string::npos,
           "REST move passes the session gate before driving axes");
    expect(move.find("Ph350Ctrl::DeviceLock") != std::string::npos &&
               move.find("DeviceLock") < move.find("admitMotion") && move.find("admitMotion") < move.find("driveAxis"),
           "REST move gates and drives under one DeviceLock");
    expect(move.find("http_require_body") < move.find("DeviceLock"), "REST move validates the body before DeviceLock");
    expect(home.find("admitMotion") != std::string::npos && home.find("goHome()") != std::string::npos,
           "REST home passes the gate and uses the shared goHome");
    expect(stop.find("admitMotion") == std::string::npos && stop.find("gateMotion") == std::string::npos,
           "REST stop is not blocked by the gate");
    expect(stop.find("haltMotion") != std::string::npos && stop.find("stopLegacy") == std::string::npos,
           "REST stop uses the four-axis halt");
    expect(rate.find("setDefaultRate") != std::string::npos && rate.find("DeviceLock") == std::string::npos &&
               rate.find("admitMotion") == std::string::npos,
           "REST rate has no bus, gate or DeviceLock");

    const std::string api = read_file("src/http_api.cpp");
    expect(api.find("http_motion_move(req)") != std::string::npos &&
               api.find("http_motion_stop}") != std::string::npos &&
               api.find("http_motion_home}") != std::string::npos && api.find("http_motion_rate}") != std::string::npos,
           "the dispatcher routes the four motion operations");

    expect(read_file("src/http_status.cpp").find("/api/ptz") == std::string::npos,
           "legacy ptz route is not registered");
    expect(read_file("src/http_status.cpp").find("admitMotion") != std::string::npos,
           "session watch still uses admitMotion");
    expect(read_file("src/cli_eth01.cpp").find("pt_.goHome()") != std::string::npos, "cli home uses the shared goHome");

    const std::string core = read_file("src/http_motion_core.cpp");
    expect(core.find("haltTracked") != std::string::npos && core.find("goHome") != std::string::npos,
           "home halts the four axes before goHome");
    const std::string ctrl = read_file("src/ph350_ctrl.cpp");
    const char *axis_methods[] = {"driveAxis", "stopAxis", "stopAxes", "expireMotion",
                                  "haltMotion", "stopLegacy"};
    for (const char *method : axis_methods) {
        const std::string name = std::string("Ph350Ctrl::") + method + "(";
        const std::string body = section(ctrl, name.c_str(), "\n}");
        expect(body.find("motion_.") < body.find("publishMotion();"),
               (std::string(method) + " publishes the motion snapshot after updating axes").c_str());
    }
    expect(ctrl.find("motion_api::homeSequence") != std::string::npos, "Ph350Ctrl::goHome runs the shared sequence");
    const std::string set_rate = section(ctrl, "bool Ph350Ctrl::setDefaultRate", "\n}");
    expect(!set_rate.empty() && set_rate.find("DeviceLock") == std::string::npos &&
               set_rate.find("motion_.") == std::string::npos,
           "default rate leaves the bus and motion state alone");

    const std::string health = section(ctrl, "void Ph350Ctrl::publishHealth", "void Ph350Ctrl::copyHealth");
    expect(health.find("next.head_error_valid = health_view_.head_error_valid") != std::string::npos &&
               health.find("next.head_error_code = health_view_.head_error_code") != std::string::npos,
           "health poll carries the cached head fault into the published snapshot");
    const std::string observe = read_file("src/http_observe.cpp");
    expect(observe.find("copyStatus") != std::string::npos && observe.find("DeviceLock") == std::string::npos &&
               observe.find("globalStopOpen") == std::string::npos,
           "status reads the published motion snapshot without DeviceLock");
}

} // namespace

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    test_parse_valid();
    test_parse_invalid();
    test_parse_rate();
    test_independent_speeds_and_order();
    test_omitted_axis_untouched();
    test_zero_is_explicit_stop();
    test_lease_expiry_sends_stop();
    test_inversion_once();
    test_partial_failure();
    test_gate_refusals_touch_no_bus();
    test_gate_verdict_table();
    test_gate_session_end_stop_failure();
    test_stop_clears_barrier();
    test_stop_failure_arms_barrier();
    test_stop_during_ota_is_silent();
    test_stop_consumes_session_end_once();
    test_home_sequence();
    test_snapshot();
    test_render();
    test_lifecycle_call_sites();
    test_call_sites();
    if (g_fails != 0) {
        std::printf("%d failed\n", g_fails);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
