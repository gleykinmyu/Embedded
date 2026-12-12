/**
 * Host-проверка HbProtocol — протокола-листа HeartBeat над Base (задача T5).
 *
 * Узел: MockTransport<2> → BaseProtocol → HbProtocol. Шаг узла — transport.tick,
 * base.tick, hb.tick (R28). Кадры между двумя узлами перекачивает pump; кадры
 * постороннего узла тест собирает сам и подаёт через inject.
 */

#include <cstdint>
#include <cstring>
#include <iostream>

#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/hb/protocol.hpp"

namespace base = smcp::proto::base;
namespace hb = smcp::proto::hb;
using hb::Reason;
using hb::Role;

namespace {

int g_fail = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL " << what << '\n';
        ++g_fail;
    }
}

using Wire = comm::MockTransport<2>;
using BaseT = smcp::proto::BaseProtocol<Wire>;
constexpr uint8_t kWireSlots = 2;

constexpr base::addr_t kA{0x01};
constexpr base::addr_t kB{0x10};
constexpr base::addr_t kC{0x11};
constexpr base::addr_t kD{0x12};

void checkBytes(const uint8_t* got, std::size_t n, const uint8_t* exp, std::size_t en, const char* what)
{
    const bool ok = n == en && std::memcmp(got, exp, n) == 0;
    if (!ok) {
        std::cerr << "FAIL " << what << " bytes";
        for (std::size_t i = 0; i < n; ++i) {
            std::cerr << ' ' << std::hex << static_cast<unsigned>(got[i]);
        }
        std::cerr << std::dec << '\n';
        ++g_fail;
    }
}

/** Независимый разбор кадра HB: Base Header, HB Header, тело по Op. */
struct HbView {
    base::Header base{};
    hb::Op op = hb::Op::Connect;
    uint16_t conn = 0;
    uint8_t extra = 0;
    bool ok = false;
};

HbView readHb(const uint8_t* data, std::size_t len)
{
    HbView view;
    bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{data, len}};
    hb::Header hh{};
    reader.object(view.base);
    reader.object(hh);
    view.op = hh.op;
    if (reader.adapter().error() != bitsery::ReaderError::NoError) {
        return view;
    }
    if (hh.op == hb::Op::Connect) {
        hb::Connect body{};
        reader.object(body);
        view.conn = body.conn.conn;
        view.extra = body.periodMs;
    } else if (hh.op == hb::Op::Ping || hh.op == hb::Op::Pong) {
        hb::Ping body{};
        reader.object(body);
        view.conn = body.conn.conn;
        view.extra = body.seq;
    } else {
        hb::Conn body{};
        reader.object(body);
        view.conn = body.conn;
    }
    view.ok = reader.adapter().error() == bitsery::ReaderError::NoError;
    return view;
}

struct Raw {
    uint8_t data[Wire::kCap]{};
    std::size_t len = 0;
    std::size_t bits = 0;

    [[nodiscard]] HbView view() const { return readHb(data, len); }
};

template <typename T>
Raw encode(T& obj)
{
    Raw raw;
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{raw.data, sizeof raw.data}};
    writer.object(obj);
    check(writer.adapter().error() == bitsery::custom::msb::WriteError::NoError, "encode");
    raw.len = writer.adapter().writtenBytesCount();
    raw.bits = writer.adapter().bitPos();
    return raw;
}

/** Кадр HB постороннего узла. Op 7 — только заголовок. */
Raw makeHb(base::Route route, hb::Op op, uint16_t conn, uint8_t extra = 0)
{
    base::Header hdr{};
    hdr.prio = base::Priority::Max;
    hdr.route = route;
    hdr.proto = base::Proto::HeartBeat;
    hb::Header hh{};
    hh.op = op;
    if (op == hb::Op::Connect) {
        hb::Connect body{};
        body.conn.conn = conn;
        body.periodMs = extra;
        comm::Frame inner{hh, body};
        comm::Frame frame{hdr, inner};
        return encode(frame);
    }
    if (op == hb::Op::Ping || op == hb::Op::Pong) {
        hb::Ping body{};
        body.conn.conn = conn;
        body.seq = extra;
        comm::Frame inner{hh, body};
        comm::Frame frame{hdr, inner};
        return encode(frame);
    }
    if (static_cast<uint8_t>(op) == 7u) {
        comm::Frame frame{hdr, hh};
        return encode(frame);
    }
    hb::Conn body{};
    body.conn = conn;
    comm::Frame inner{hh, body};
    comm::Frame frame{hdr, inner};
    return encode(frame);
}

template <class HbT>
struct Events : hb::IHbListener {
    HbT* hb = nullptr;
    int ups = 0;
    int downs = 0;
    int accepts = 0;
    int inside = 0;
    bool inCommand = false;
    bool accept = true;
    base::addr_t upPeer{};
    Role role = Role::Slave;
    base::addr_t downPeer{};
    Reason why = Reason::Closed;
    base::addr_t closeOnUp{};
    base::addr_t connectOnDown{};

    void onConnected(base::addr_t peer, Role r) override
    {
        inside += inCommand ? 1 : 0;
        ++ups;
        upPeer = peer;
        role = r;
        if (closeOnUp == peer) {
            hb->close(peer);
        }
    }

    void onDisconnected(base::addr_t peer, Reason reason) override
    {
        inside += inCommand ? 1 : 0;
        ++downs;
        downPeer = peer;
        why = reason;
        if (connectOnDown.isUnicast()) {
            const base::addr_t next = connectOnDown;
            connectOnDown = base::addr_t{};
            hb->connect(next);
        }
    }

    bool onAccept(base::addr_t) override
    {
        inside += inCommand ? 1 : 0;
        ++accepts;
        return accept;
    }
};

template <std::size_t Cap = 2>
struct Node {
    using HbT = hb::HbProtocol<BaseT, Cap>;

    explicit Node(base::addr_t self)
        : addr(self)
        , base(wire)
        , ctl(base)
        , hb(base, ev)
    {
        ev.hb = &hb;
        check(ctl.setAddress(self), "node address");
    }

    ~Node() { (void)wire.close(); }

    void tick(MISC::time_t now)
    {
        wire.tick(now);
        base.tick(now);
        hb.tick(now);
    }

    void connect(base::addr_t peer, uint8_t periodMs = hb::kDefaultPeriodMs)
    {
        ev.inCommand = true;
        hb.connect(peer, periodMs);
        ev.inCommand = false;
    }

    void close(base::addr_t peer)
    {
        ev.inCommand = true;
        hb.close(peer);
        ev.inCommand = false;
    }

    void stop()
    {
        ev.inCommand = true;
        hb.stop();
        ev.inCommand = false;
    }

    [[nodiscard]] int occupied() const
    {
        int n = 0;
        for (uint8_t i = 0; i < kWireSlots; ++i) {
            n += wire.slotChannel(i) != nullptr ? 1 : 0;
        }
        return n;
    }

    void inject(const Raw& raw) { check(wire.inject(raw.data, raw.len), "inject"); }

    base::addr_t addr;
    Wire wire;
    BaseT base;
    BaseT::Control ctl;
    Events<HbT> ev;
    HbT hb;
};

/** Все занятые слоты @a from: отдать @a to (или потерять) и завершить. Первый кадр — в @a first. */
template <class From, class To>
int pump(From& from, To* to, Raw* first = nullptr)
{
    int n = 0;
    for (uint8_t i = 0; i < kWireSlots; ++i) {
        if (from.wire.slotChannel(i) == nullptr) {
            continue;
        }
        if (first != nullptr && n == 0) {
            std::memcpy(first->data, from.wire.data(i), from.wire.size(i));
            first->len = from.wire.size(i);
            first->bits = from.wire.bits(i);
        }
        if (to != nullptr) {
            check(to->wire.inject(from.wire.data(i), from.wire.size(i)), "pump inject");
        }
        check(from.wire.complete(i, true), "pump complete");
        ++n;
    }
    return n;
}

template <class From>
int drop(From& from, Raw* first = nullptr)
{
    return pump(from, static_cast<From*>(nullptr), first);
}

/** Master a → Slave b: Connect, ConnectAck; a в Up на шаге @a t. */
template <class A, class B>
void handshake(A& a, B& b, MISC::time_t t)
{
    a.connect(b.addr);
    a.tick(t);
    check(pump(a, &b) == 1, "connect out");
    b.tick(t);
    check(pump(b, &a) == 1, "ack out");
    a.tick(t);
}

/** Один Ping от a и Pong от b на шаге @a t. */
template <class A, class B>
void beat(A& a, B& b, MISC::time_t t, Raw* ping = nullptr, Raw* pong = nullptr)
{
    a.tick(t);
    a.tick(t);
    check(pump(a, &b, ping) == 1, "ping out");
    b.tick(t);
    check(pump(b, &a, pong) == 1, "pong out");
    a.tick(t);
}

void testFrames()
{
    static_assert(hb::PingPdu::kId == base::Proto::HeartBeat, "hb pdu key");
    Node<> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);

    MISC::time_t t = 1;
    for (int i = 0; i < 6; ++i, t += 100) {
        a.connect(kB);
        a.close(kB);
        a.tick(t);
        (void)drop(a);
        a.tick(t + 90);
    }
    check(a.ev.downs == 6 && a.ev.why == Reason::Closed && a.ev.ups == 0, "six closed attempts");

    Raw raw;
    b.ev.accept = false;
    a.connect(kB);
    a.tick(t);
    check(pump(a, &b, &raw) == 1, "connect 7 out");
    check(raw.bits == hb::kConnectFrameBits, "connect width");
    const uint8_t connect7[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
    checkBytes(raw.data, raw.len, connect7, sizeof connect7, "connect image (proto_check)");
    b.tick(t);
    check(b.ev.accepts == 1 && b.hb.available() == 2, "refused accept takes no slot");
    check(pump(b, &a, &raw) == 1, "busy out");
    check(raw.bits == hb::kConnFrameBits, "busy width");
    const uint8_t busy7[] = {0x00, 0x90, 0x68, 0x00, 0x38, 0x00};
    checkBytes(raw.data, raw.len, busy7, sizeof busy7, "busy image");
    a.tick(t);
    check(a.ev.downs == 7 && a.ev.why == Reason::Busy && a.ev.ups == 0, "busy ends the connect");

    b.ev.accept = true;
    t += 10;
    a.connect(kB);
    a.tick(t);
    check(pump(a, &b, &raw) == 1, "connect 8 out");
    const uint8_t connect8[] = {0x08, 0x01, 0x60, 0x00, 0x40, 0x00, 0xC8};
    checkBytes(raw.data, raw.len, connect8, sizeof connect8, "connect image, new conn");
    b.tick(t);
    check(pump(b, &a, &raw) == 1, "ack out");
    const uint8_t ack8[] = {0x00, 0x90, 0x64, 0x00, 0x40, 0x00};
    checkBytes(raw.data, raw.len, ack8, sizeof ack8, "connect ack image");
    a.tick(t);
    Raw pong;
    beat(a, b, t + 25, &raw, &pong);
    check(raw.bits == hb::kPingFrameBits && pong.bits == hb::kPingFrameBits, "ping width");
    const uint8_t ping8[] = {0x08, 0x01, 0x6C, 0x00, 0x40, 0x00, 0x00};
    checkBytes(raw.data, raw.len, ping8, sizeof ping8, "ping image");
    const uint8_t pong8[] = {0x00, 0x90, 0x70, 0x00, 0x40, 0x00, 0x00};
    checkBytes(pong.data, pong.len, pong8, sizeof pong8, "pong image");
    a.close(kB);
    a.tick(t + 30);
    check(pump(a, &b, &raw) == 1, "disconnect out");
    const uint8_t disc8[] = {0x08, 0x01, 0x74, 0x00, 0x40, 0x00};
    checkBytes(raw.data, raw.len, disc8, sizeof disc8, "disconnect image");
    b.tick(t + 30);
    check(pump(b, &a, &raw) == 1, "disconnect ack out");
    const uint8_t dack8[] = {0x00, 0x90, 0x78, 0x00, 0x40, 0x00};
    checkBytes(raw.data, raw.len, dack8, sizeof dack8, "disconnect ack image");
    a.tick(t + 30);
    check(a.wire.transmitted() == 6u + 1u + 3u, "frames of a");
}

void testEstablish()
{
    Node<> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);
    a.connect(kB);
    check(a.ev.ups == 0 && a.ev.downs == 0 && a.hb.hasConnection(kB) && !a.hb.isUp(kB),
          "connect returns nothing, no event inside");
    check(a.hb.available() == 1, "master slot taken");
    a.connect(kB, 50);
    a.tick(1);
    check(a.occupied() == 1, "repeat connect: one Connect");
    Raw raw;
    check(pump(a, &b, &raw) == 1 && raw.view().op == hb::Op::Connect && raw.view().extra == 25,
          "repeat connect keeps period");
    const uint16_t conn = raw.view().conn;
    b.tick(1);
    check(b.ev.accepts == 1 && b.hb.hasConnection(kA) && !b.hb.isUp(kA), "slave connecting");
    check(pump(b, &a, &raw) == 1 && raw.view().op == hb::Op::ConnectAck && raw.view().conn == conn, "ack");
    b.tick(2);
    b.tick(3);
    check(b.ev.ups == 0 && !b.hb.isUp(kA), "S1: slave is not Up by sending ConnectAck");

    a.wire.tick(3);
    check(a.hb.isUp(kB) && a.ev.ups == 0, "master Up on ConnectAck, reported by hb tick");
    a.base.tick(3);
    a.hb.tick(3);
    check(a.ev.ups == 1 && a.ev.upPeer == kB && a.ev.role == Role::Master, "master onConnected");
    a.tick(27);
    check(a.occupied() == 0, "no ping before period");
    a.tick(28);
    check(a.occupied() == 0, "ping requested by hb tick");
    a.tick(28);
    check(pump(a, &b, &raw) == 1 && raw.view().op == hb::Op::Ping && raw.view().conn == conn
              && raw.view().extra == 0,
          "first ping after period");
    b.tick(28);
    check(b.ev.ups == 1 && b.ev.role == Role::Slave && b.ev.upPeer == kA, "S1: slave Up by first ping");
    check(pump(b, &a, &raw) == 1 && raw.view().op == hb::Op::Pong && raw.view().extra == 0, "pong");
    a.tick(28);
    check(a.ev.inside == 0 && b.ev.inside == 0, "no callback inside commands");
    check(a.ev.downs == 0 && b.ev.downs == 0, "no losses");
}

void testBeatAndLoss()
{
    Node<> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);
    handshake(a, b, 0);
    Raw ping;
    Raw pong;
    MISC::time_t t = 0;
    for (unsigned i = 0; i < 260; ++i) {
        t += 25;
        beat(a, b, t, &ping, &pong);
        check(ping.view().extra == uint8_t(i) && pong.view().extra == uint8_t(i), "seq advances and echoes");
    }
    check(a.ev.ups == 1 && b.ev.ups == 1 && a.ev.downs == 0 && b.ev.downs == 0, "link holds");

    for (MISC::time_t now = t + 1; now < t + 75; ++now) {
        a.tick(now);
        b.tick(now);
        (void)drop(a);
    }
    check(a.hb.isUp(kB) && b.hb.isUp(kA) && a.ev.downs == 0 && b.ev.downs == 0, "inside three periods");
    a.tick(t + 75);
    b.tick(t + 75);
    check(a.ev.downs == 1 && a.ev.why == Reason::Lost && a.ev.downPeer == kB, "master lost after silence");
    check(b.ev.downs == 1 && b.ev.why == Reason::Lost && b.ev.downPeer == kA, "slave lost after silence");
    (void)drop(a);
    a.tick(t + 76);
    check(a.occupied() == 0 && a.hb.available() == 2 && b.hb.available() == 2, "slots free");
}

void testDelayedPing()
{
    Node<> a(kA), b(kB);
    a.tick(0);
    b.tick(0);
    handshake(a, b, 0);
    a.tick(25);
    a.tick(26);
    a.tick(50);
    a.tick(51);
    check(a.occupied() == 1, "one physical ping per connection");
    check(pump(a, &b) == 1, "delayed ping");
    b.tick(52);
    check(pump(b, &a) == 1, "delayed pong");
    a.tick(53);
    a.tick(76);
    check(a.hb.isUp(kB), "delayed physical ping did not supersede itself");
}

void testStalePong()
{
    Node<> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);
    handshake(a, b, 0);
    a.tick(25);
    a.tick(25);
    check(pump(a, &b) == 1, "ping 0");
    b.tick(25);
    Raw pong0;
    check(drop(b, &pong0) == 1 && pong0.view().extra == 0, "pong 0 held");
    a.tick(50);
    a.tick(50);
    Raw ping1;
    check(drop(a, &ping1) == 1 && ping1.view().extra == 1, "ping 1 expects seq 1");
    a.inject(pong0);
    a.tick(51);
    a.tick(74);
    check(a.hb.isUp(kB), "inside window of ConnectAck");
    (void)drop(a);
    a.tick(75);
    check(a.ev.downs == 1 && a.ev.why == Reason::Lost, "pong with old seq does not extend");

    Node<> c(kA);
    Node<> d(kB);
    c.tick(0);
    d.tick(0);
    handshake(c, d, 0);
    beat(c, d, 25, nullptr, &pong0);
    c.inject(pong0);
    c.tick(30);
    for (MISC::time_t now = 31; now < 100; ++now) {
        c.tick(now);
        (void)drop(c);
    }
    check(c.hb.isUp(kB), "valid pong extends to 100");
    c.tick(100);
    check(c.ev.downs == 1 && c.ev.why == Reason::Lost, "repeated pong does not extend");
}

void testClose()
{
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        beat(a, b, 25);
        b.close(kA);
        b.close(kA);
        check(b.ev.downs == 0, "no event inside close");
        b.tick(26);
        Raw raw;
        check(pump(b, &a, &raw) == 1 && raw.view().op == hb::Op::Disconnect, "slave disconnect");
        b.tick(27);
        check(b.occupied() == 0, "second close: no second Disconnect");
        a.tick(27);
        check(a.ev.downs == 1 && a.ev.why == Reason::PeerClosed && a.ev.downPeer == kB, "master: peer closed");
        check(pump(a, &b, &raw) == 1 && raw.view().op == hb::Op::DisconnectAck, "master answers");
        check(a.hb.available() == 2, "answered connection frees its slot at once");
        b.tick(28);
        check(b.ev.downs == 1 && b.ev.why == Reason::Closed && b.ev.downPeer == kA, "slave: closed");
        b.close(kC);
        b.tick(29);
        check(b.ev.downs == 1, "close of unknown peer: nothing");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        a.close(kB);
        a.tick(1);
        check(drop(a) == 1, "disconnect lost");
        a.tick(75);
        check(a.ev.downs == 0, "closing waits three periods");
        a.tick(76);
        check(a.ev.downs == 1 && a.ev.why == Reason::Closed, "closed by deadline without ack");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        beat(a, b, 25);
        a.close(kB);
        b.close(kA);
        a.tick(30);
        b.tick(30);
        check(pump(a, &b) == 1 && pump(b, &a) == 1, "both disconnect");
        a.tick(31);
        b.tick(31);
        check(a.ev.why == Reason::Closed && b.ev.why == Reason::Closed && a.ev.downs == 1 && b.ev.downs == 1,
              "simultaneous close: closed on both sides");
        Raw ra;
        Raw rb;
        check(pump(a, &b, &ra) == 1 && pump(b, &a, &rb) == 1 && ra.view().op == hb::Op::DisconnectAck
                  && rb.view().op == hb::Op::DisconnectAck,
              "both answer");
        a.tick(32);
        b.tick(32);
        check(a.ev.downs == 1 && b.ev.downs == 1 && a.occupied() == 0 && b.occupied() == 0, "late acks ignored");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.ev.closeOnUp = kB;
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        check(a.ev.ups == 1 && a.ev.downs == 0, "close from onConnected");
        a.tick(1);
        Raw raw;
        check(pump(a, &b, &raw) == 1 && raw.view().op == hb::Op::Disconnect, "disconnect after onConnected");
        b.tick(1);
        check(b.ev.downs == 1 && b.ev.why == Reason::PeerClosed && b.ev.ups == 0,
              "accepted slave that never was Up: one onDisconnected");
        check(pump(b, &a) == 1, "ack");
        a.tick(2);
        check(a.ev.downs == 1 && a.ev.why == Reason::Closed, "master closed");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        a.connect(kB);
        a.close(kB);
        a.tick(1);
        Raw raw;
        check(pump(a, &b, &raw) == 1 && raw.view().op == hb::Op::Disconnect, "close before Connect left");
        b.tick(1);
        check(b.occupied() == 0 && b.ev.accepts == 0, "unknown disconnect ignored");
        a.tick(76);
        check(a.ev.downs == 1 && a.ev.why == Reason::Closed && a.ev.ups == 0, "one result for the connect");
    }
}

void testRefusals()
{
    Node<> a(kA);
    a.tick(0);
    a.connect(kB, 0);
    a.connect(kA);
    a.connect(base::addr_t::kBroadcast);
    a.connect(base::addr_t{0x80});
    check(a.ev.downs == 0 && a.hb.available() == 2, "refused inside: nothing yet");
    a.tick(1);
    check(a.ev.downs == 4 && a.ev.why == Reason::Invalid && a.ev.downPeer == base::addr_t{0x80},
          "invalid arguments on tick");
    a.tick(2);
    check(a.ev.downs == 4 && a.occupied() == 0, "exactly once, nothing sent");

    a.connect(kB);
    a.connect(kC);
    a.connect(kD);
    a.tick(3);
    check(a.ev.downs == 5 && a.ev.why == Reason::NoSlot && a.ev.downPeer == kD, "no slot");
    check(a.occupied() == 2 && a.hb.hasConnection(kB) && a.hb.hasConnection(kC), "two connects out");
    (void)drop(a);

    a.ctl.disableTx();
    a.connect(base::addr_t{0x20});
    a.tick(4);
    check(a.ev.why == Reason::LinkDown && a.ev.downs >= 6, "base not ready: link down");
    check(!a.hb.hasConnection(kB) && !a.hb.hasConnection(kC), "down ended the others");
    const int downs = a.ev.downs;
    a.tick(5);
    check(a.ev.downs == downs && downs == 8, "each reported once");
    a.ctl.enableTx();
    a.tick(6);

    for (uint8_t i = 0; i < Node<>::HbT::kRefusals; ++i) {
        a.connect(base::addr_t{static_cast<uint8_t>(0x30 + i)}, 0);
    }
    a.tick(7);
    check(a.ev.downs == downs + Node<>::HbT::kRefusals, "refusal queue holds kRefusals");

    check(a.wire.close(), "close transport");
    a.connect(kB);
    a.tick(8);
    check(a.ev.why == Reason::LinkDown && a.ev.downs == downs + Node<>::HbT::kRefusals + 1, "closed transport");
    a.wire.open();
    a.tick(9);
    a.stop();
    a.connect(kB);
    a.tick(10);
    check(a.ev.why == Reason::Stopped && a.ev.inside == 0, "stopped protocol refuses");
    a.hb.start();
    a.connect(kB);
    a.tick(11);
    check(a.hb.hasConnection(kB) && a.occupied() == 1, "start allows connect");
    (void)drop(a);
}

void testIncoming()
{
    {
        Node<> b(kB);
        b.tick(0);
        b.inject(makeHb(base::Route{kB, kC}, hb::Op::Connect, 0x21, 25));
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Connect, 0x22, 25));
        b.tick(1);
        check(b.ev.accepts == 2 && b.hb.available() == 0 && pump(b, static_cast<Node<>*>(nullptr)) == 2,
              "two slaves, two acks");
        Node<> a(kA);
        a.tick(1);
        a.connect(kB);
        a.tick(2);
        check(pump(a, &b) == 1, "connect to a full node");
        b.tick(2);
        Raw raw;
        check(b.ev.accepts == 2, "no slot: onAccept not asked");
        check(pump(b, &a, &raw) == 1 && raw.view().op == hb::Op::Busy && raw.view().base.route.dst == kA,
              "no slot: busy");
        a.tick(2);
        check(a.ev.downs == 1 && a.ev.why == Reason::Busy, "initiator: busy");

        b.inject(makeHb(base::Route{kB, kC}, hb::Op::Ping, 0x21, 5));
        b.tick(3);
        check(drop(b, &raw) == 1 && raw.view().op == hb::Op::Pong && raw.view().extra == 5, "slave c up");
        b.inject(makeHb(base::Route{kB, kC}, hb::Op::Connect, 0x40, 25));
        b.tick(4);
        check(drop(b, &raw) == 1 && raw.view().op == hb::Op::Busy && raw.view().conn == 0x40,
              "other conn on an Up slave: busy");
        check(b.hb.isUp(kC), "old link remains");
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Connect, 0x41, 25));
        b.tick(5);
        check(b.occupied() == 0 && b.hb.hasConnection(kD), "other conn on a connecting slave: ignored");

        b.inject(makeHb(base::Route{kB, kC}, hb::Op::Connect, 0x21, 25));
        b.tick(70);
        check(drop(b, &raw) == 1 && raw.view().op == hb::Op::ConnectAck && raw.view().conn == 0x21,
              "repeat connect: ack again");
        b.tick(77);
        check(b.hb.isUp(kC), "inside the ping window");
        b.tick(78);
        check(!b.hb.hasConnection(kC) && b.ev.why == Reason::Lost, "repeat connect does not feed the link");
    }
    {
        Node<> b(kB);
        b.tick(0);
        b.ev.accept = false;
        constexpr uint8_t kConnects = Node<>::HbT::kReplies + 3u;
        for (uint8_t i = 0; i < kConnects; ++i) {
            b.inject(makeHb(base::Route{kB, base::addr_t{static_cast<uint8_t>(0x20 + i)}}, hb::Op::Connect, i, 25));
        }
        b.tick(1);
        b.tick(2);
        b.tick(3);
        b.tick(4);
        check(b.occupied() == 2 && b.ev.accepts == kConnects, "two Busy in flight, FIFO full");
        int busy = 0;
        for (MISC::time_t now = 5; now < 12; ++now) {
            busy += drop(b);
            b.tick(now);
        }
        check(busy == Node<>::HbT::kReplies + 2, "reply queue overflow drops the newest");
        check(b.hb.available() == 2, "busy takes no slot");
    }
}

void testDown()
{
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        beat(a, b, 25);
        const std::size_t sent = a.wire.transmitted();
        check(a.wire.close(), "close a");
        check(a.ev.downs == 0, "no event inside transport close");
        a.tick(26);
        check(a.ev.downs == 1 && a.ev.why == Reason::LinkDown && a.ev.ups == 1, "link down");
        a.wire.open();
        a.tick(27);
        a.tick(28);
        check(a.wire.transmitted() == sent && a.occupied() == 0, "no disconnect on the wire");
        for (MISC::time_t now = 29; now <= 100; ++now) {
            b.tick(now);
        }
        check(b.ev.downs == 1 && b.ev.why == Reason::Lost, "peer finds out by silence");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        beat(a, b, 25);
        const std::size_t sent = b.wire.transmitted();
        b.ctl.disableTx();
        b.tick(26);
        check(b.ev.downs == 1 && b.ev.why == Reason::LinkDown, "tx disabled: link down");
        a.tick(50);
        a.tick(50);
        check(pump(a, &b) == 1, "ping to a muted slave");
        b.tick(50);
        check(b.wire.transmitted() == sent && b.occupied() == 0, "muted slave sends nothing");
        b.ctl.enableTx();
        b.tick(51);
        check(b.occupied() == 0 && !b.hb.hasConnection(kA), "Up again: nothing old revives");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        a.tick(25);
        a.tick(25);
        check(a.occupied() == 1, "ping in the driver");
        const std::size_t sent = a.wire.transmitted();
        a.stop();
        check(a.ev.downs == 0, "no event inside stop");
        check(pump(a, &b) == 1, "frame in the driver is finished");
        a.tick(26);
        check(a.ev.downs == 1 && a.ev.why == Reason::Stopped, "stopped on tick");
        a.tick(27);
        check(a.wire.transmitted() == sent, "stop sends no disconnect");
        b.tick(26);
        (void)drop(b);
        a.inject(makeHb(base::Route{kA, kC}, hb::Op::Connect, 3, 25));
        a.tick(28);
        check(a.ev.accepts == 0 && a.occupied() == 0, "stopped protocol does not answer");
    }
    {
        Node<> a(kA);
        Node<> b(kB);
        a.tick(0);
        b.tick(0);
        handshake(a, b, 0);
        check(a.ctl.setAddress(kC), "move address");
        a.tick(1);
        check(a.ev.downs == 1 && a.ev.why == Reason::LinkDown, "address move ends connections");
        a.connect(kB);
        a.tick(2);
        Raw raw;
        check(drop(a, &raw) == 1 && raw.view().base.route.src == kC, "new connect from the new address");
    }
}

void testSlotReuse()
{
    Node<1> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);
    handshake(a, b, 0);
    beat(a, b, 25);
    a.close(kB);
    a.tick(30);
    check(a.occupied() == 1, "disconnect in the driver");
    check(b.wire.inject(a.wire.data(0), a.wire.size(0)), "copy disconnect, slot stays busy");
    b.tick(30);
    check(b.ev.why == Reason::PeerClosed && pump(b, &a) == 1, "peer answers");
    a.ev.connectOnDown = kC;
    a.tick(31);
    check(a.ev.downs == 1 && a.ev.why == Reason::Closed, "closed while its frame is in the driver");
    check(a.hb.hasConnection(kC) && a.hb.available() == 0, "the only slot reused from onDisconnected");
    Raw raw;
    std::memcpy(raw.data, a.wire.data(0), a.wire.size(0));
    raw.len = a.wire.size(0);
    check(a.occupied() == 1 && raw.view().op == hb::Op::Disconnect && raw.view().base.route.dst == kB,
          "old frame untouched");
    a.tick(32);
    check(a.wire.transmitted() == 4u && a.occupied() == 2, "new connection uses free slot");
    check(std::memcmp(raw.data, a.wire.data(0), raw.len) == 0, "disconnect still intact");
    std::memcpy(raw.data, a.wire.data(1), a.wire.size(1));
    raw.len = a.wire.size(1);
    raw.bits = a.wire.bits(1);
    check(raw.view().op == hb::Op::Connect && raw.view().base.route.dst == kC
              && raw.view().conn == 2, "same channel writes the new connection");
    check(a.wire.complete(1, true), "new frame finishes first");
    a.tick(33);
    check(a.hb.hasConnection(kC) && drop(a) == 1, "old frame finished");
    a.tick(34);
    check(a.occupied() == 0 && a.ev.downs == 1, "nothing lost, nothing extra");
}

void testEdges()
{
    {
        Node<> b(kB);
        b.tick(0);
        b.inject(makeHb(base::Route{kC, kD}, hb::Op::Connect, 1, 25));
        b.inject(makeHb(base::Route{base::addr_t::kBroadcast, kD}, hb::Op::Connect, 1, 25));
        b.tick(1);
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Connect, 1, 0));
        const Raw op7 = makeHb(base::Route{kB, kD}, static_cast<hb::Op>(7), 0);
        check(op7.bits == hb::kReservedFrameBits, "op 7 width");
        b.inject(op7);
        b.tick(2);
        b.inject(makeHb(base::Route{kB, base::addr_t::kNone}, hb::Op::Connect, 1, 25));
        Raw shortConnect = makeHb(base::Route{kB, kD}, hb::Op::Connect, 1, 25);
        shortConnect.len = 5;
        b.inject(shortConnect);
        b.tick(3);
        check(b.ev.accepts == 0 && b.occupied() == 0 && b.hb.available() == 2,
              "not for me, broadcast, period 0, op 7, src None, short: dropped");

        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Connect, 4, 25));
        b.tick(4);
        check(drop(b) == 1, "slave d");
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Ping, 9, 1));
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Pong, 4, 1));
        b.tick(5);
        check(b.occupied() == 0 && !b.hb.isUp(kD) && b.ev.ups == 0, "wrong conn ping and pong to slave ignored");
        Raw shortPing = makeHb(base::Route{kB, kD}, hb::Op::Ping, 4, 1);
        shortPing.len = 4;
        b.inject(shortPing);
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Disconnect, 9));
        b.tick(6);
        check(b.occupied() == 0 && b.hb.hasConnection(kD) && !b.hb.isUp(kD), "short ping, foreign disconnect");
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Busy, 4));
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::ConnectAck, 4));
        b.tick(7);
        check(b.hb.hasConnection(kD) && !b.hb.isUp(kD) && b.ev.downs == 0, "busy and ack to a slave ignored");
    }
    {
        Node<> b(kB);
        b.tick(0);
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Connect, 1, 25));
        b.inject(makeHb(base::Route{kB, kD}, hb::Op::Ping, 1, 4));
        b.tick(1);
        Raw first;
        check(b.occupied() == 2 && b.ev.ups == 1, "ping behind connect: Up in the same tick");
        uint8_t ops = 0;
        for (uint8_t i = 0; i < kWireSlots; ++i) {
            const HbView v = readHb(b.wire.data(i), b.wire.size(i));
            ops = static_cast<uint8_t>(ops | (1u << static_cast<uint8_t>(v.op)));
            if (v.op == hb::Op::Pong) {
                check(v.extra == 4, "pong of the held ping");
            }
        }
        check(ops == ((1u << 1u) | (1u << 4u)), "ack and pong");
        (void)drop(b, &first);
    }
    {
        Node<> a(kA);
        a.tick(0);
        a.connect(kB);
        a.tick(1);
        Raw raw;
        check(drop(a, &raw) == 1, "connect");
        const uint16_t conn = raw.view().conn;
        a.inject(makeHb(base::Route{kA, kB}, hb::Op::ConnectAck, static_cast<uint16_t>(conn + 1u)));
        a.inject(makeHb(base::Route{kA, kB}, hb::Op::Busy, static_cast<uint16_t>(conn + 1u)));
        a.tick(2);
        check(a.hb.hasConnection(kB) && !a.hb.isUp(kB) && a.ev.downs == 0, "wrong conn ack and busy ignored");
        a.inject(makeHb(base::Route{kA, kB}, hb::Op::Ping, conn, 0));
        a.inject(makeHb(base::Route{kA, kB}, hb::Op::ConnectAck, conn));
        a.tick(3);
        check(a.occupied() == 0 && a.ev.ups == 1, "ping to a master ignored, ack accepted");
        a.inject(makeHb(base::Route{kA, kB}, hb::Op::Connect, conn, 25));
        a.tick(4);
        check(a.occupied() == 0 && a.ev.accepts == 0, "connect from the peer of a master ignored");
        for (MISC::time_t now = 5; now < 78; ++now) {
            a.tick(now);
            (void)drop(a);
        }
        check(a.hb.isUp(kB), "no pong yet inside the window");
        a.tick(78);
        a.tick(79);
        check(a.ev.why == Reason::Lost && a.occupied() == 0, "deadline does not send a ping");
    }
}

void testClock()
{
    const MISC::time_t t0 = 0xFFFFFFFFu - 40u;
    Node<> a(kA);
    Node<> b(kB);
    a.tick(t0);
    b.tick(t0);
    handshake(a, b, t0);
    beat(a, b, t0 + 25u);
    beat(a, b, t0 + 50u);
    check(t0 + 50u == 9u && a.ev.ups == 1 && b.ev.ups == 1, "beats across the wrap");
    const MISC::time_t last = t0 + 50u;
    for (MISC::time_t now = last + 1u; now != last + 75u; ++now) {
        a.tick(now);
        b.tick(now);
        (void)drop(a);
    }
    check(a.hb.isUp(kB) && b.hb.isUp(kA), "no false loss after wrap");
    a.tick(last + 75u);
    b.tick(last + 75u);
    check(a.ev.why == Reason::Lost && b.ev.why == Reason::Lost && a.ev.downs == 1 && b.ev.downs == 1,
          "loss on time after wrap");

    Node<> c(kA);
    const MISC::time_t t1 = 0xFFFFFFFFu - 10u;
    c.tick(t1);
    c.connect(kB);
    c.tick(t1);
    (void)drop(c);
    c.tick(t1 + 74u);
    check(c.hb.hasConnection(kB), "connecting across the wrap");
    c.tick(t1 + 75u);
    check(c.ev.why == Reason::Lost && c.ev.downs == 1, "connect without answer lost across the wrap");
}

void testCrossed()
{
    Node<> a(kA);
    Node<> b(kB);
    a.tick(0);
    b.tick(0);
    a.connect(kB);
    b.connect(kA);
    a.tick(1);
    b.tick(1);
    Raw fromA;
    Raw fromB;
    check(pump(a, &b, &fromA) == 1 && pump(b, &a, &fromB) == 1, "crossed connects out");
    check(fromA.view().op == hb::Op::Connect && fromB.view().op == hb::Op::Connect, "both send connect");
    a.tick(1);
    b.tick(1);
    check(a.occupied() == 0, "lower address ignores the crossed connect");
    Raw ack;
    check(pump(b, &a, &ack) == 1, "higher address answers");
    check(ack.view().op == hb::Op::ConnectAck && ack.view().conn == fromA.view().conn, "ack carries conn of the lower");
    a.tick(1);
    check(a.ev.ups == 1 && a.ev.role == Role::Master && a.ev.upPeer == kB, "lower is master");
    for (MISC::time_t t = 26; t <= 126; t += 25) {
        beat(a, b, t);
    }
    check(b.ev.ups == 1 && b.ev.role == Role::Slave && b.ev.upPeer == kA, "higher is slave");
    check(b.ev.accepts == 0, "crossed connect is not offered to onAccept");
    check(a.ev.downs == 0 && b.ev.downs == 0 && a.hb.isUp(kB) && b.hb.isUp(kA), "crossed connection lives");
}

} // namespace

int main()
{
    testFrames();
    testEstablish();
    testBeatAndLoss();
    testDelayedPing();
    testStalePong();
    testClose();
    testRefusals();
    testIncoming();
    testDown();
    testSlotReuse();
    testEdges();
    testClock();
    testCrossed();
    std::cout << "sizeof host Hb<2>=" << sizeof(Node<>::HbT) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK hb\n";
    return 0;
}
