/**
 * Хостовая проверка сборки узла SMCP: smcp::proto::Node над MockTransport.
 *
 * Протоколы по отдельности проверяют base_check, arp_check и hb_check. Здесь — что они
 * вместе собираются без предварительных объявлений, делят один транспорт и Base, и
 * сквозной сценарий двух узлов: поиск имени, соединение, обмен, закрытие, отказ линка.
 */

#include <cstdint>
#include <cstring>
#include <iostream>
#include <type_traits>

#include "bitsery/custom/extensions.hpp"
#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/node.hpp"
#include "smcp/new_smcp/proto/fault/header.hpp"
#include "smcp/new_smcp/proto/ncp/header.hpp"

namespace base = smcp::proto::base;
namespace arp = smcp::proto::arp;
namespace hb = smcp::proto::hb;
using smcp::proto::Name;

namespace {

int g_fail = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL " << what << '\n';
        ++g_fail;
    }
}

Name makeName(const char* text)
{
    Name name{};
    for (std::size_t i = 0; text[i] != 0 && i < smcp::proto::kNodeNameLen; ++i) {
        name.text[i] = text[i];
    }
    return name;
}

template <typename T>
bool writeObject(uint8_t* dst, std::size_t cap, std::size_t& len, T& obj)
{
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{dst, cap}};
    writer.object(obj);
    if (writer.adapter().error() != bitsery::custom::msb::WriteError::NoError) {
        return false;
    }
    len = writer.adapter().writtenBytesCount();
    return true;
}

template <hb::Op Operation, typename Body, typename = void>
struct PduOk : std::false_type {};

template <hb::Op Operation, typename Body>
struct PduOk<Operation, Body, std::void_t<typename hb::Pdu<Operation, Body>::body_type>> : std::true_type {};

static_assert(arp::Header::kId == base::Proto::Arp, "arp id");
static_assert(smcp::proto::fault::Header::kId == base::Proto::Fault, "fault id");
static_assert(smcp::proto::ncp::Header::kId == base::Proto::Ncp, "ncp id");
static_assert(hb::PingPdu::kId == base::Proto::HeartBeat, "hb id");
static_assert(hb::PingPdu::kOp == hb::Op::Ping, "ping op");
static_assert(sizeof(hb::PingPdu) == sizeof(hb::Ping), "static op is not a field");
static_assert(PduOk<hb::Op::Ping, hb::Ping>::value, "ping pdu");
static_assert(PduOk<hb::Op::Connect, hb::Connect>::value, "connect pdu");
static_assert(!PduOk<hb::Op::Ping, hb::Conn>::value, "ping body is not conn");
static_assert(!PduOk<hb::Op::Connect, hb::Ping>::value, "connect body is not ping");
static_assert(!PduOk<static_cast<hb::Op>(7), hb::Conn>::value, "reserved op has no pdu");

using Wire = comm::MockTransport<2>;
using NodeT = smcp::proto::Node<Wire, 2>;
using St = comm::Job::Status;

static_assert(comm::IsService<Wire>::value, "transport is a service");
static_assert(comm::IsService<NodeT::Base>::value, "base is a service");
static_assert(NodeT::Base::kPayloadBits == base::kPayloadBits, "base budget");

constexpr MISC::time_t kArpTimeoutMs = 50;

/** Приложение узла: Listener-ы протоколов и владелец операции поиска. */
struct App : arp::IArpListener, hb::IHbListener, comm::IJobOwner {
    arp::Resolve resolve;
    int resolveDone = 0;
    int reps = 0;
    base::addr_t repFrom{};
    int ups = 0;
    int downs = 0;
    hb::Role role = hb::Role::Master;
    hb::Reason why = hb::Reason::Closed;
    base::addr_t peer{};
    bool accept = true;

    App() { resolve.owner = this; }

    void onDone(comm::Job&) noexcept override { ++resolveDone; }

    void onRep(const Name&, base::addr_t address) override
    {
        ++reps;
        repFrom = address;
    }

    void onConnected(base::addr_t from, hb::Role r) override
    {
        ++ups;
        peer = from;
        role = r;
    }

    void onDisconnected(base::addr_t from, hb::Reason reason) override
    {
        ++downs;
        peer = from;
        why = reason;
    }

    bool onAccept(base::addr_t) override { return accept; }
};

/** Транспорт, приложение и узел. Порядок членов — порядок сборки. */
struct Station {
    Station(uint8_t address, const char* name)
        : name(makeName(name))
        , node(wire, this->name, app, app, kArpTimeoutMs)
    {
        check(node.ncp.assign(base::addr_t{address}), "station address");
        node.tick(0);
        check(wire.complete(0, true), "probe completed");
        node.tick(1);
        node.tick(51);
        check(node.base.isReady(), "quiet interval");
    }

    ~Station()
    {
        node.stop();
        (void)wire.close();
    }

    void tick(MISC::time_t now) { node.tick(52 + now); }

    Wire wire;
    App app;
    Name name;
    NodeT node;
};

/** Кадры из слотов @a from: отдать @a to (nullptr — потерять) и завершить слоты. */
int pump(Station& from, Station* to)
{
    int moved = 0;
    for (uint8_t slot = 0; slot < 2; ++slot) {
        if (from.wire.slotChannel(slot) == nullptr) {
            continue;
        }
        if (to != nullptr) {
            check(to->wire.inject(from.wire.data(slot), from.wire.size(slot)), "inject");
        }
        check(from.wire.complete(slot, true), "complete slot");
        ++moved;
    }
    return moved;
}

/** Шаги по 1 мс с обменом в обе стороны. */
MISC::time_t run(Station& a, Station& b, MISC::time_t now, int steps)
{
    for (int i = 0; i < steps; ++i, ++now) {
        a.tick(now);
        b.tick(now);
        (void)pump(a, &b);
        (void)pump(b, &a);
    }
    return now;
}

bool slotIs(const Station& s, uint8_t slot, const uint8_t* bytes, std::size_t n)
{
    return s.wire.size(slot) == n && std::memcmp(s.wire.data(slot), bytes, n) == 0;
}

void testResolveConnectClose()
{
    Station a(0x01, "NODE0001");
    Station b(0x10, "NODE0010");
    a.tick(0);
    b.tick(0);

    b.app.resolve.name = a.name;
    b.node.arp.resolve(b.app.resolve);
    check(b.app.resolveDone == 0, "resolve returns nothing, result later");
    b.tick(1);
    check(pump(b, &a) == 1, "req out");
    a.tick(2);
    const uint8_t repImage[] = {0xFF, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    check(slotIs(a, 0, repImage, sizeof repImage), "rep image from node");
    check(pump(a, &b) == 1, "rep out");
    b.tick(3);
    check(b.app.reps == 1 && b.app.repFrom == base::addr_t{0x01}, "listener sees rep");
    check(b.app.resolveDone == 1 && b.app.resolve.status() == St::Ok
              && b.app.resolve.address() == base::addr_t{0x01},
          "resolve ok in the same node tick");

    b.node.heart.connect(b.app.resolve.address());
    check(b.app.ups == 0 && b.app.downs == 0, "connect returns nothing");
    MISC::time_t now = run(a, b, 4, 40);
    check(b.app.ups == 1 && b.app.role == hb::Role::Master && b.app.peer == base::addr_t{0x01}, "master up");
    check(a.app.ups == 1 && a.app.role == hb::Role::Slave && a.app.peer == base::addr_t{0x10}, "slave up");

    now = run(a, b, now, 300);
    check(a.app.downs == 0 && b.app.downs == 0, "heartbeat keeps the link");
    check(a.node.heart.isUp(base::addr_t{0x10}) && b.node.heart.isUp(base::addr_t{0x01}), "both up");

    b.node.heart.close(base::addr_t{0x01});
    check(b.app.downs == 0, "close returns nothing");
    now = run(a, b, now, 10);
    check(b.app.downs == 1 && b.app.why == hb::Reason::Closed, "master closed");
    check(a.app.downs == 1 && a.app.why == hb::Reason::PeerClosed, "slave sees peer close");
    check(a.node.heart.available() == 2u && b.node.heart.available() == 2u, "slots free");
}

void testLinkLoss()
{
    Station a(0x01, "NODE0001");
    Station b(0x10, "NODE0010");
    MISC::time_t now = run(a, b, 0, 2);
    b.node.heart.connect(base::addr_t{0x01});
    now = run(a, b, now, 40);
    check(a.app.ups == 1 && b.app.ups == 1, "connected before loss");

    a.node.ncp.stop();
    now = run(a, b, now, 2);
    check(a.app.downs == 1 && a.app.why == hb::Reason::LinkDown, "local tx disabled is link down");
    now = run(a, b, now, 100);
    check(b.app.downs == 1 && b.app.why == hb::Reason::Lost, "peer detects silence");

    check(a.node.ncp.assign(1), "restart");
    now = run(a, b, now, 55);
    b.node.heart.connect(base::addr_t{0x01});
    now = run(a, b, now, 40);
    check(a.app.ups == 2 && b.app.ups == 2, "reconnect after tx enabled");
    (void)now;
}

void testSharedTransport()
{
    Station a(0x01, "NODE0001");
    a.tick(0);
    uint8_t raw[16]{};
    std::size_t len = 0;

    smcp::proto::ncp::Header ncp{};
    base::Header hdr{};
    hdr.prio = base::Priority::Max;
    hdr.route = base::Route{base::addr_t::kBroadcast, base::addr_t::kNone};
    hdr.proto = base::Proto::Ncp;
    comm::Frame ncpFrame{hdr, ncp};
    check(writeObject(raw, sizeof raw, len, ncpFrame), "ncp frame");
    check(a.wire.inject(raw, len), "inject ncp");

    arp::Header req{};
    req.op = arp::Op::Req;
    req.name = a.name;
    hdr.prio = base::Priority::Low;
    hdr.route = base::Route{base::addr_t::kBroadcast, base::addr_t{0x20}};
    hdr.proto = base::Proto::Arp;
    comm::Frame arpFrame{hdr, req};
    check(writeObject(raw, sizeof raw, len, arpFrame), "arp frame");
    check(a.wire.inject(raw, len), "inject arp");

    hb::ConnectPdu connect{};
    connect.body.conn.conn = 6;
    connect.body.periodMs = 25;
    hdr.prio = base::Priority::Max;
    hdr.route = base::Route{base::addr_t{0x01}, base::addr_t{0x11}};
    hdr.proto = base::Proto::HeartBeat;
    comm::Frame hbFrame{hdr, connect};
    check(writeObject(raw, sizeof raw, len, hbFrame), "hb frame");
    check(a.wire.inject(raw, len), "inject hb");

    a.tick(1);
    a.tick(2);
    check(a.wire.transmitted() == 3u, "malformed probe dropped after startup, arp and hb both answered");
    check(a.node.heart.hasConnection(base::addr_t{0x11}), "incoming connect accepted");
    bool maxFirst = false;
    for (uint8_t slot = 0; slot < 2; ++slot) {
        if (a.wire.slotChannel(slot) != nullptr && (a.wire.data(slot)[0] >> 6) == 0u) {
            maxFirst = true;
        }
    }
    check(maxFirst, "connect ack carries Max priority");
}

void testShutdownInFlight()
{
    Station a(0x01, "NODE0001");
    Station b(0x10, "NODE0010");
    MISC::time_t now = run(a, b, 0, 2);
    b.node.heart.connect(base::addr_t{0x01});
    b.app.resolve.name = makeName("NOBODY00");
    b.node.arp.resolve(b.app.resolve);
    b.tick(now);
    check(b.wire.slotChannel(0) != nullptr && b.wire.slotChannel(1) != nullptr, "frames in flight at shutdown");
}

} // namespace

int main()
{
    testResolveConnectClose();
    testLinkLoss();
    testSharedTransport();
    testShutdownInFlight();
    std::cout << "sizeof host Node<Mock<2>,2>=" << sizeof(NodeT) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failed\n";
        return 1;
    }
    std::cout << "OK proto\n";
    return 0;
}
