/**
 * Host-проверка разделения Protocol и Service.
 * Время задаётся аргументом, задержек нет.
 */

#include <cstdint>
#include <cstring>
#include <iostream>
#include <type_traits>

#include "bitsery/custom/extensions.hpp"
#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/proto/arp/service.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/hb/service.hpp"

namespace base = smcp::proto::base;
namespace arp = smcp::proto::arp;
namespace hb = smcp::proto::hb;
using smcp::proto::BaseProtocol;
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

void fillName(Name& name, const char* text)
{
    for (char& ch : name.text) {
        ch = 0;
    }
    for (std::size_t i = 0; text[i] != 0 && i < smcp::proto::kNodeNameLen; ++i) {
        name.text[i] = text[i];
    }
}

bool sameName(const Name& a, const Name& b)
{
    return std::memcmp(a.text, b.text, smcp::proto::kNodeNameLen) == 0;
}

template <typename T>
bool writeObject(uint8_t* dst, std::size_t cap, std::size_t& len, std::size_t& bits, T& obj)
{
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{dst, cap}};
    writer.object(obj);
    const auto& out = writer.adapter();
    if (out.error() != bitsery::custom::msb::WriteError::NoError) {
        return false;
    }
    len = out.writtenBytesCount();
    bits = out.bitPos();
    return true;
}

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

using Port = comm::MockTransport<1>;

struct ArpSink {
    int n = 0;
    base::Header base{};
    arp::Header hdr{};

    void onReceive(const base::Header& header, const arp::Header& arpHdr)
    {
        ++n;
        base = header;
        hdr = arpHdr;
    }
};

struct HbSink {
    int n = 0;
    hb::Op op = hb::Op::Connect;
    uint16_t conn = 0;
    uint8_t extra = 0;
    bool sawExtra = false;

    void onReceive(const base::Header&, const hb::Header& hdr, const hb::Connect& body)
    {
        ++n;
        op = hdr.op;
        conn = body.conn.conn;
        extra = body.periodMs;
        sawExtra = true;
    }

    void onReceive(const base::Header&, const hb::Header& hdr, const hb::Conn& body)
    {
        ++n;
        op = hdr.op;
        conn = body.conn;
        sawExtra = false;
    }

    void onReceive(const base::Header&, const hb::Header& hdr, const hb::Ping& body)
    {
        ++n;
        op = hdr.op;
        conn = body.conn.conn;
        extra = body.seq;
        sawExtra = true;
    }
};

struct ArpRig {
    struct Proto;
    using Wire = BaseProtocol<Port, Proto>;
    struct Proto : arp::ArpProtocol<Wire, ArpSink> {
        Proto(Wire& lower, ArpSink& upper)
            : arp::ArpProtocol<Wire, ArpSink>(lower, upper)
        {}
    };

    Port port;
    ArpSink sink;
    Wire base;
    Proto proto;

    ArpRig()
        : base(port, proto)
        , proto(base, sink)
    {}

    ~ArpRig() { (void)port.close(); }
};

struct HbRig {
    struct Proto;
    using Wire = BaseProtocol<Port, Proto>;
    struct Proto : hb::HbProtocol<Wire, HbSink> {
        Proto(Wire& lower, HbSink& upper)
            : hb::HbProtocol<Wire, HbSink>(lower, upper)
        {}
    };

    Port port;
    HbSink sink;
    Wire base;
    Proto proto;

    HbRig()
        : base(port, proto)
        , proto(base, sink)
    {}

    ~HbRig() { (void)port.close(); }
};

struct ArpTx : comm::ITxJobOwner {
    ArpRig::Proto* proto = nullptr;
    base::Route route{base::addr_t::kBroadcast, base::addr_t{0x01}};
    arp::Op op = arp::Op::Req;
    Name name{};
    comm::TxJob job;
    int done = 0;

    explicit ArpTx(ArpRig::Proto& protocol)
        : proto(&protocol)
        , job(*this)
    {}

    void onTxReady(comm::TxJob& tx) noexcept override { (void)proto->send(tx, route, op, name); }
    void onTxDone(comm::TxJob&) noexcept override { ++done; }
};

struct HbTx : comm::ITxJobOwner {
    HbRig::Proto* proto = nullptr;
    base::Route route{base::addr_t{0x10}, base::addr_t{0x01}};
    hb::Op op = hb::Op::Connect;
    uint16_t conn = 7;
    uint8_t extra = 25;
    comm::TxJob job;

    explicit HbTx(HbRig::Proto& protocol)
        : proto(&protocol)
        , job(*this)
    {}

    void onTxReady(comm::TxJob& tx) noexcept override
    {
        hb::Header hdr{};
        hdr.op = op;
        if (op == hb::Op::Connect) {
            hb::Connect body{};
            body.conn.conn = conn;
            body.periodMs = extra;
            (void)proto->send(tx, route, hdr, body);
            return;
        }
        if (op == hb::Op::Ping || op == hb::Op::Pong) {
            hb::Ping body{};
            body.conn.conn = conn;
            body.seq = extra;
            (void)proto->send(tx, route, hdr, body);
            return;
        }
        hb::Conn body{};
        body.conn = conn;
        (void)proto->send(tx, route, hdr, body);
    }

    void onTxDone(comm::TxJob&) noexcept override {}
};

bool putArp(uint8_t* dst, std::size_t cap, std::size_t& len, base::Route route, arp::Op op, const Name& name)
{
    base::Header hdr{};
    hdr.prio = base::Priority::Max;
    hdr.route = route;
    hdr.proto = base::Proto::Arp;
    arp::Header ah{};
    ah.op = op;
    ah.name = name;
    comm::Frame frame{hdr, ah};
    std::size_t bits = 0;
    return writeObject(dst, cap, len, bits, frame);
}

bool putHb(uint8_t* dst, std::size_t cap, std::size_t& len, std::size_t& bits, base::Route route, hb::Op op,
           uint16_t conn, uint8_t extra)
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
        return writeObject(dst, cap, len, bits, frame);
    }
    if (op == hb::Op::Ping || op == hb::Op::Pong) {
        hb::Ping body{};
        body.conn.conn = conn;
        body.seq = extra;
        comm::Frame inner{hh, body};
        comm::Frame frame{hdr, inner};
        return writeObject(dst, cap, len, bits, frame);
    }
    if (op == static_cast<hb::Op>(7)) {
        comm::Frame frame{hdr, hh};
        return writeObject(dst, cap, len, bits, frame);
    }
    hb::Conn body{};
    body.conn = conn;
    comm::Frame inner{hh, body};
    comm::Frame frame{hdr, inner};
    return writeObject(dst, cap, len, bits, frame);
}

struct HbView {
    base::Header base{};
    hb::Header op{};
    uint16_t conn = 0;
    uint8_t extra = 0;
    bool ok = false;
};

HbView readHb(const uint8_t* data, std::size_t len)
{
    HbView view;
    bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{data, len}};
    reader.object(view.base);
    reader.object(view.op);
    if (reader.adapter().error() != bitsery::ReaderError::NoError) {
        return view;
    }
    switch (view.op.op) {
    case hb::Op::Connect: {
        hb::Connect body{};
        reader.object(body);
        view.conn = body.conn.conn;
        view.extra = body.periodMs;
        break;
    }
    case hb::Op::Ping:
    case hb::Op::Pong: {
        hb::Ping body{};
        reader.object(body);
        view.conn = body.conn.conn;
        view.extra = body.seq;
        break;
    }
    default: {
        if (view.op.op == static_cast<hb::Op>(7)) {
            view.ok = true;
            return view;
        }
        hb::Conn body{};
        reader.object(body);
        view.conn = body.conn;
        break;
    }
    }
    view.ok = reader.adapter().error() == bitsery::ReaderError::NoError;
    return view;
}

void testProtocols()
{
    static_assert(!std::is_polymorphic<ArpRig::Proto>::value, "arp concrete");
    static_assert(!std::is_polymorphic<HbRig::Proto>::value, "hb concrete");

    ArpRig arpBox;
    ArpTx tx{arpBox.proto};
    fillName(tx.name, "NODE0001");
    check(arpBox.proto.requestTx(tx.job), "arp req queue");
    arpBox.port.tick(arpBox.base, 0);
    check(arpBox.port.bits(0) == arp::kFrameBits, "req width");
    const uint8_t repImage[] = {0x3F, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    check(arpBox.port.complete(0, true), "req complete");
    arpBox.port.tick(arpBox.base, 0);
    tx.op = arp::Op::Rep;
    check(arpBox.proto.requestTx(tx.job), "arp rep queue");
    arpBox.port.tick(arpBox.base, 1);
    checkBytes(arpBox.port.data(0), arpBox.port.size(0), repImage, sizeof repImage, "rep image");
    check(arpBox.port.complete(0, true), "rep complete");
    arpBox.port.tick(arpBox.base, 1);

    tx.route = base::Route{base::addr_t{0x10}, base::addr_t{0x01}};
    check(arpBox.proto.requestTx(tx.job), "bad route queue");
    arpBox.port.tick(arpBox.base, 2);
    check(tx.job.status() == comm::Job::Status::Failed, "unicast arp rejected");
    arpBox.port.tick(arpBox.base, 2);

    uint8_t raw[16]{};
    std::size_t len = 0;
    const base::Route bcast{base::addr_t::kBroadcast, base::addr_t{0x10}};
    Name full{};
    fillName(full, "ABCDEFGH");
    check(putArp(raw, sizeof raw, len, bcast, arp::Op::Req, full), "req encode");
    check(arpBox.port.inject(raw, len), "inject req");
    arpBox.port.tick(arpBox.base, 3);
    check(arpBox.sink.n == 1 && arpBox.sink.hdr.op == arp::Op::Req, "req reaches upper");
    check(sameName(arpBox.sink.hdr.name, full) && arpBox.port.slotJob(0) == nullptr, "protocol does not reply");

    check(putArp(raw, sizeof raw, len, bcast, arp::Op::Rep, full), "rep encode");
    check(arpBox.port.inject(raw, len), "inject rep");
    arpBox.port.tick(arpBox.base, 4);
    check(arpBox.sink.n == 2 && arpBox.sink.hdr.op == arp::Op::Rep, "rep reaches upper");
    check(arpBox.sink.base.route.src == base::addr_t{0x10} && sameName(arpBox.sink.hdr.name, full), "rep source");

    check(putArp(raw, sizeof raw, len, bcast, static_cast<arp::Op>(2), full), "bad op");
    check(arpBox.port.inject(raw, len), "inject bad op");
    check(putArp(raw, sizeof raw, len, base::Route{base::addr_t{0x10}, base::addr_t{0x02}}, arp::Op::Req, full),
          "uni encode");
    check(arpBox.port.inject(raw, len), "inject uni");
    arpBox.port.tick(arpBox.base, 5);
    check(arpBox.sink.n == 2, "bad op and unicast dropped");
    check(putArp(raw, sizeof raw, len, bcast, arp::Op::Req, full), "trunc source");
    check(arpBox.port.inject(raw, 4), "inject trunc");
    arpBox.port.tick(arpBox.base, 6);
    check(arpBox.sink.n == 2 && arpBox.port.slotJob(0) == nullptr, "truncated arp dropped");

    HbRig hbBox;
    HbTx htx{hbBox.proto};
    const hb::Op ops[] = {hb::Op::Connect, hb::Op::ConnectAck, hb::Op::Busy, hb::Op::Ping,
                          hb::Op::Pong,     hb::Op::Disconnect, hb::Op::DisconnectAck};
    for (hb::Op op : ops) {
        htx.op = op;
        htx.conn = 7;
        htx.extra = op == hb::Op::Connect ? 25 : 9;
        htx.route = (op == hb::Op::Pong || op == hb::Op::Busy)
                        ? base::Route{base::addr_t{0x01}, base::addr_t{0x10}}
                        : base::Route{base::addr_t{0x10}, base::addr_t{0x01}};
        check(hbBox.proto.requestTx(htx.job), "hb queue");
        hbBox.port.tick(hbBox.base, 0);
        const HbView view = readHb(hbBox.port.data(0), hbBox.port.size(0));
        check(view.ok && view.op.op == op && view.conn == 7, "hb roundtrip");
        const std::size_t expectBits =
            (op == hb::Op::Connect || op == hb::Op::Ping || op == hb::Op::Pong) ? hb::kConnectFrameBits
                                                                                 : hb::kConnFrameBits;
        check(hbBox.port.bits(0) == expectBits, "hb width");
        uint8_t copy[16]{};
        const std::size_t n = hbBox.port.size(0);
        std::memcpy(copy, hbBox.port.data(0), n);
        check(hbBox.port.complete(0, true), "hb complete");
        hbBox.port.tick(hbBox.base, 0);
        check(hbBox.port.inject(copy, n), "hb inject");
        hbBox.port.tick(hbBox.base, 1);
    }
    check(hbBox.sink.n == 7 && hbBox.sink.op == hb::Op::DisconnectAck, "seven hb frames");

    htx.op = hb::Op::Connect;
    htx.extra = 25;
    htx.conn = 7;
    htx.route = base::Route{base::addr_t{0x10}, base::addr_t{0x01}};
    check(hbBox.proto.requestTx(htx.job), "connect image queue");
    hbBox.port.tick(hbBox.base, 2);
    const uint8_t connectImage[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
    checkBytes(hbBox.port.data(0), hbBox.port.size(0), connectImage, sizeof connectImage, "connect image");
    check(hbBox.port.complete(0, true), "connect image done");
    hbBox.port.tick(hbBox.base, 2);

    std::size_t bits = 0;
    const int before = hbBox.sink.n;
    const base::Route toUs{base::addr_t{0x01}, base::addr_t{0x10}};
    check(putHb(raw, sizeof raw, len, bits, toUs, hb::Op::Connect, 7, 0), "period 0 frame");
    check(hbBox.port.inject(raw, len), "inject period 0");
    hbBox.port.tick(hbBox.base, 3);
    check(hbBox.sink.n == before + 1 && hbBox.sink.extra == 0 && hbBox.sink.op == hb::Op::Connect,
          "period 0 is delivered");
    check(putHb(raw, sizeof raw, len, bits, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}},
                hb::Op::Connect, 7, 25),
          "hb bcast");
    check(hbBox.port.inject(raw, len), "inject hb bcast");
    check(putHb(raw, sizeof raw, len, bits, toUs, static_cast<hb::Op>(7), 0, 0), "op7");
    check(bits == hb::kReservedFrameBits, "op7 width");
    check(hbBox.port.inject(raw, len), "inject op7");
    hbBox.port.tick(hbBox.base, 4);
    check(hbBox.sink.n == before + 1, "broadcast and reserved op dropped");
    check(putHb(raw, sizeof raw, len, bits, toUs, hb::Op::Ping, 7, 1), "short ping");
    check(hbBox.port.inject(raw, 4), "inject short ping");
    hbBox.port.tick(hbBox.base, 5);
    check(hbBox.sink.n == before + 1 && hbBox.port.slotJob(0) == nullptr, "short hb dropped");
}

struct Note {
    int resolved = 0;
    int timeouts = 0;
    base::addr_t addr{};
    Name name{};

    void onResolved(base::addr_t address, const Name& got)
    {
        ++resolved;
        addr = address;
        name = got;
    }

    void onResolveTimeout(const Name& got)
    {
        ++timeouts;
        name = got;
    }
};

struct Stack {
    using PortT = Port;
    using Base = BaseProtocol<PortT, Stack>;
    using ArpSvc = arp::ArpService<Base, Note>;
    using HbSvc = hb::HbService<Base>;
    using ArpProto = arp::ArpProtocol<Base, ArpSvc>;
    using HbProto = hb::HbProtocol<Base, HbSvc>;

    PortT port;
    arp::Identity id{};
    Note note;
    ArpSvc arpSvc;
    HbSvc hbSvc;
    Base base;
    ArpProto arp;
    HbProto heart;
    int other = 0;

    Stack()
        : arpSvc(arp, id, note)
        , hbSvc(heart, id.address)
        , base(port, *this)
        , arp(base, arpSvc)
        , heart(base, hbSvc)
    {
        id.address = base::addr_t{0x01};
        fillName(id.name, "NODE0001");
    }

    ~Stack() { (void)port.close(); }

    void onReceive(const base::Header& header, bitsery::custom::Reader& reader)
    {
        switch (header.proto) {
        case base::Proto::Arp:
            arp.onReceive(header, reader);
            break;
        case base::Proto::HeartBeat:
            heart.onReceive(header, reader);
            break;
        default:
            ++other;
            break;
        }
    }
};

void step(Stack& stack, MISC::time_t now)
{
    stack.hbSvc.at(now);
    stack.port.tick(stack.base, now);
    stack.arpSvc.tick(now);
    stack.hbSvc.tick(now);
    stack.port.tick(stack.base, now);
}

bool takeSlot(Stack& stack, MISC::time_t now, uint8_t* dst, std::size_t& len, std::size_t& bits)
{
    if (stack.port.slotJob(0) == nullptr) {
        return false;
    }
    len = stack.port.size(0);
    bits = stack.port.bits(0);
    if (len != 0u && dst != nullptr) {
        std::memcpy(dst, stack.port.data(0), len);
    }
    if (!stack.port.complete(0, true)) {
        return false;
    }
    stack.hbSvc.at(now);
    stack.port.tick(stack.base, now);
    return true;
}

struct NcpBits {
    uint8_t op = 0;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<3>(s, op);
    }
};

void testArpService()
{
    Stack stack;
    Name query{};
    fillName(query, "OTHER001");
    check(stack.arpSvc.resolve(query, 0, 50), "resolve starts");
    check(!stack.arpSvc.resolve(query, 0, 50), "second resolve waits");
    step(stack, 0);
    uint8_t got[16]{};
    std::size_t len = 0;
    std::size_t bits = 0;
    check(takeSlot(stack, 0, got, len, bits), "req sent");
    bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{got, len}};
    base::Header hdr{};
    arp::Header ah{};
    reader.object(hdr);
    reader.object(ah);
    check(ah.op == arp::Op::Req && sameName(ah.name, query) && hdr.route.isBroadcast(), "search req");

    uint8_t raw[16]{};
    const base::Route fromPeer{base::addr_t::kBroadcast, base::addr_t{0x10}};
    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Rep, query), "answer encode");
    check(stack.port.inject(raw, len), "inject answer");
    step(stack, 10);
    check(!stack.arpSvc.seeking() && stack.note.resolved == 1, "search completed");
    check(stack.note.addr == base::addr_t{0x10} && sameName(stack.note.name, query), "mapping notified");

    Name again{};
    fillName(again, "OTHER002");
    check(stack.arpSvc.resolve(again, 20, 50), "second search");
    step(stack, 20);
    check(takeSlot(stack, 20, got, len, bits), "second req sent");
    step(stack, 69);
    check(stack.arpSvc.seeking() && stack.note.timeouts == 0, "before timeout");
    step(stack, 70);
    check(!stack.arpSvc.seeking() && stack.note.timeouts == 1 && sameName(stack.note.name, again), "search timeout");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Rep, again), "late rep");
    check(stack.port.inject(raw, len), "inject late");
    step(stack, 71);
    check(stack.note.resolved == 2 && !stack.arpSvc.seeking(), "unsolicited rep notifies");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, stack.id.name), "local req");
    check(stack.port.inject(raw, len), "inject local");
    Name foreign{};
    fillName(foreign, "ABCDEFGH");
    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, foreign), "foreign req");
    check(stack.port.inject(raw, len), "inject foreign");
    step(stack, 80);
    check(takeSlot(stack, 80, got, len, bits), "one rep for local name");
    reader = bitsery::custom::Reader{bitsery::custom::msb::InputAdapter<>{got, len}};
    reader.object(hdr);
    reader.object(ah);
    check(ah.op == arp::Op::Rep && sameName(ah.name, stack.id.name) && hdr.route.src == stack.id.address, "rep snapshot");
    check(stack.port.slotJob(0) == nullptr, "foreign req adds no second job");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, stack.id.name), "active req");
    check(stack.port.inject(raw, len), "inject active");
    step(stack, 90);
    check(stack.arpSvc.repBusy(), "rep active");
    check(stack.port.inject(raw, len), "req during active rep");
    step(stack, 91);
    check(stack.arpSvc.repBusy(), "follow-up waits for the active job");
    check(takeSlot(stack, 91, got, len, bits), "first rep finishes");
    check(stack.port.slotJob(0) != nullptr, "one rep follows the active transmission");
    check(takeSlot(stack, 91, got, len, bits), "follow-up rep done");
}

void testHbService()
{
    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Connect, 4,
                    0),
              "bad period");
        check(stack.port.inject(raw, len), "inject bad period");
        step(stack, 0);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.b().phase() == hb::Phase::Idle, "no context");
        check(stack.port.slotJob(0) == nullptr, "period 0 sends nothing");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Connect, 1,
                    25),
              "slave a");
        check(stack.port.inject(raw, len), "inject a");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x11}}, hb::Op::Connect, 2,
                    25),
              "slave b");
        check(stack.port.inject(raw, len), "inject b");
        step(stack, 0);
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "ack a");
        check(takeSlot(stack, 0, got, len, bits), "ack b");
        check(stack.hbSvc.a().phase() == hb::Phase::Up && stack.hbSvc.a().peer() == base::addr_t{0x10} &&
                  stack.hbSvc.a().conn() == 1,
              "handler a by address");
        check(stack.hbSvc.b().phase() == hb::Phase::Up && stack.hbSvc.b().peer() == base::addr_t{0x11} &&
                  stack.hbSvc.b().conn() == 2,
              "handler b by address");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Ping, 9, 3),
              "wrong conn");
        check(stack.port.inject(raw, len), "inject wrong conn");
        step(stack, 10);
        check(stack.port.slotJob(0) == nullptr && stack.hbSvc.a().phase() == hb::Phase::Up, "wrong conn is not a ping");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Ping, 1, 3),
              "ping a");
        check(stack.port.inject(raw, len), "inject ping a");
        step(stack, 20);
        check(takeSlot(stack, 20, got, len, bits), "pong a");
        const HbView pong = readHb(got, len);
        check(pong.ok && pong.op.op == hb::Op::Pong && pong.conn == 1 && pong.extra == 3, "pong of a");
        check(stack.hbSvc.b().lost() == 0 && stack.hbSvc.b().phase() == hb::Phase::Up, "b not touched by a");

        step(stack, 74);
        check(stack.hbSvc.a().phase() == hb::Phase::Up && stack.hbSvc.b().phase() == hb::Phase::Up, "inside b window");
        step(stack, 75);
        check(stack.hbSvc.b().phase() == hb::Phase::Idle && stack.hbSvc.b().lost() == 1, "b lost on its own clock");
        check(stack.hbSvc.a().phase() == hb::Phase::Up && stack.hbSvc.a().lost() == 0, "a kept by its ping");
        step(stack, 94);
        check(stack.hbSvc.a().phase() == hb::Phase::Up, "a still inside its window");
        step(stack, 95);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.a().lost() == 1, "a loses later");
    }

    {
        Stack stack;
        check(stack.hbSvc.open(base::addr_t{0x10}, 7, 25, 0), "master open");
        check(stack.hbSvc.a().role() == hb::Role::Master && stack.hbSvc.a().phase() == hb::Phase::Connecting,
              "master slot");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "master connect");
        const uint8_t connectImage[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
        checkBytes(got, len, connectImage, sizeof connectImage, "service connect image");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "ack");
        check(stack.port.inject(raw, len), "inject ack");
        step(stack, 0);
        check(stack.hbSvc.a().phase() == hb::Phase::Up, "master up");

        step(stack, 25);
        check(takeSlot(stack, 25, got, len, bits), "ping out");
        const HbView ping = readHb(got, len);
        check(ping.ok && ping.op.op == hb::Op::Ping && ping.extra == 0, "transmitted seq");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Pong, 7, 9),
              "wrong pong");
        check(stack.port.inject(raw, len), "inject wrong pong");
        step(stack, 25);
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Pong, 7,
                    ping.extra),
              "good pong");
        check(stack.port.inject(raw, len), "inject good pong");
        step(stack, 25);
        step(stack, 25 + 75u - 1u);
        check(stack.hbSvc.a().phase() == hb::Phase::Up, "pong holds the link");
        step(stack, 25 + 75u);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.a().lost() == 1, "master silence");
        if (stack.port.slotJob(0) != nullptr) {
            check(takeSlot(stack, 100, got, len, bits), "late ping finishes");
        }
        check(!stack.hbSvc.a().txBusy(), "master job idle");
    }

    {
        Stack stack;
        check(stack.hbSvc.open(base::addr_t{0x10}, 7, 25, 0), "refuse open");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "refuse connect out");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "refuse ack");
        check(stack.port.inject(raw, len), "inject refuse ack");
        step(stack, 0);
        stack.port.refuseNext();
        step(stack, 25);
        check(stack.hbSvc.a().phase() == hb::Phase::Up, "rejected ping is not acceptance");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Pong, 7, 0),
              "pong of unsent");
        check(stack.port.inject(raw, len), "inject unsent pong");
        step(stack, 25);
        step(stack, 75);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.a().lost() == 1, "loss follows the ack");
    }

    {
        Stack stack;
        check(stack.hbSvc.open(base::addr_t{0x10}, 7, 0, 0) == false, "master rejects period 0");
        check(stack.hbSvc.open(base::addr_t{0x10}, 7, 25, 0), "busy open");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "busy connect out");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Busy, 7, 0),
              "busy frame");
        check(stack.port.inject(raw, len), "inject busy");
        step(stack, 1);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.a().busyCount() == 1 &&
                  stack.hbSvc.a().lost() == 0,
              "busy frees the master");
    }

    {
        Stack stack;
        check(stack.hbSvc.open(base::addr_t{0x10}, 7, 25, 0), "close open");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "close connect");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "close ack");
        check(stack.port.inject(raw, len), "inject close ack");
        step(stack, 0);
        check(stack.hbSvc.a().close(5), "local close");
        step(stack, 5);
        check(takeSlot(stack, 5, got, len, bits), "disconnect out");
        check(readHb(got, len).op.op == hb::Op::Disconnect, "disconnect op");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}},
                    hb::Op::DisconnectAck, 7, 0),
              "dack");
        check(stack.port.inject(raw, len), "inject dack");
        step(stack, 6);
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && stack.hbSvc.a().closedCount() == 1, "master closed");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "peer connect");
        check(stack.port.inject(raw, len), "inject peer");
        step(stack, 0);
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "peer ack");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "repeat connect");
        check(stack.port.inject(raw, len), "inject repeat");
        step(stack, 5);
        check(takeSlot(stack, 5, got, len, bits), "repeat ack");
        check(readHb(got, len).op.op == hb::Op::ConnectAck && stack.hbSvc.a().conn() == 4, "same conn stays");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Connect, 8,
                    25),
              "other conn");
        check(stack.port.inject(raw, len), "inject other conn");
        step(stack, 6);
        check(takeSlot(stack, 6, got, len, bits), "busy for other conn");
        check(readHb(got, len).op.op == hb::Op::Busy && stack.hbSvc.a().phase() == hb::Phase::Up, "old link remains");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x10}}, hb::Op::Disconnect,
                    4, 0),
              "remote disc");
        check(stack.port.inject(raw, len), "inject remote disc");
        step(stack, 7);
        check(takeSlot(stack, 7, got, len, bits), "disc ack");
        check(readHb(got, len).op.op == hb::Op::DisconnectAck && stack.hbSvc.a().closedCount() == 1, "slave closed");
    }

    {
        Stack stack;
        check(stack.hbSvc.open(base::addr_t{0x10}, 1, 25, 0), "fill a");
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x11}}, hb::Op::Connect, 2,
                    25),
              "fill b");
        check(stack.port.inject(raw, len), "inject fill");
        step(stack, 0);
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "drain connect");
        check(takeSlot(stack, 0, got, len, bits), "drain ack");
        check(stack.hbSvc.a().phase() != hb::Phase::Idle && stack.hbSvc.b().phase() == hb::Phase::Up, "both held");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x12}}, hb::Op::Connect, 3,
                    25),
              "third");
        check(stack.port.inject(raw, len), "inject third");
        step(stack, 1);
        check(takeSlot(stack, 1, got, len, bits), "capacity busy");
        const HbView busy = readHb(got, len);
        check(busy.ok && busy.op.op == hb::Op::Busy && busy.conn == 3, "busy to the new peer");
        check(stack.hbSvc.a().conn() == 1 && stack.hbSvc.b().conn() == 2, "existing conns stay");
    }

    {
        Stack stack;
        check(stack.port.close(), "session close");
        check(!stack.hbSvc.open(base::addr_t{0x10}, 1, 25, 0), "closed transport");
        check(stack.hbSvc.a().phase() == hb::Phase::Idle && !stack.hbSvc.a().txBusy(), "no job on closed port");
    }
}

void testComposition()
{
    static_assert(!std::is_polymorphic<Stack::ArpProto>::value, "owned arp");
    static_assert(!std::is_polymorphic<Stack::HbProto>::value, "owned hb");
    static_assert(Stack::HbSvc::kCapacity == 2u, "fixed hb capacity");

    Stack stack;
    uint8_t raw[16]{};
    std::size_t len = 0;
    std::size_t bits = 0;
    Name seen{};
    fillName(seen, "NODE0001");
    check(putArp(raw, sizeof raw, len, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}}, arp::Op::Rep, seen),
          "comp arp");
    check(stack.port.inject(raw, len), "inject comp arp");
    check(putHb(raw, sizeof raw, len, bits, base::Route{stack.id.address, base::addr_t{0x11}}, hb::Op::Connect, 6, 25),
          "comp hb");
    check(stack.port.inject(raw, len), "inject comp hb");
    step(stack, 0);
    check(stack.note.resolved == 1 && stack.note.addr == base::addr_t{0x10}, "dispatcher arp");
    check(stack.hbSvc.a().phase() == hb::Phase::Up && stack.hbSvc.a().conn() == 6, "dispatcher hb");
    check(stack.other == 0, "both claimed");
    uint8_t got[16]{};
    check(takeSlot(stack, 0, got, len, bits), "comp ack");

    NcpBits ncp{};
    base::Header hdr{};
    hdr.prio = base::Priority::Max;
    hdr.route = base::Route{base::addr_t::kBroadcast, base::addr_t::kNone};
    hdr.proto = base::Proto::Ncp;
    comm::Frame frame{hdr, ncp};
    check(writeObject(raw, sizeof raw, len, bits, frame), "ncp");
    check(stack.port.inject(raw, len), "inject ncp");
    step(stack, 1);
    check(stack.other == 1 && stack.note.resolved == 1 && stack.hbSvc.a().phase() == hb::Phase::Up, "ncp left alone");
}

} // namespace

int main()
{
    testProtocols();
    testArpService();
    testHbService();
    testComposition();
    if (g_fail != 0) {
        std::cerr << g_fail << " failed\n";
        return 1;
    }
    std::cout << "OK proto\n";
    return 0;
}
