/**
 * Host-проверка протоколов ARP и HeartBeat.
 * Время задаётся аргументом. Transport::tick вызывается один раз на шаг:
 * передача, поставленная таймером, уходит на следующем шаге.
 */

#include <cstdint>
#include <cstring>
#include <iostream>
#include <type_traits>

#include "bitsery/custom/extensions.hpp"
#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/proto/arp/protocol.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/fault/header.hpp"
#include "smcp/new_smcp/proto/hb/protocol.hpp"
#include "smcp/new_smcp/proto/ncp/header.hpp"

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

template <hb::Op Operation, typename Body, typename = void>
struct PduOk : std::false_type {};

template <hb::Op Operation, typename Body>
struct PduOk<Operation, Body, std::void_t<typename hb::Pdu<Operation, Body>::body_type>> : std::true_type {};

struct Watch {
    int up = 0;
    int down = 0;
    base::addr_t peer{};
    hb::Phase phase = hb::Phase::Idle;
    hb::Stop why = hb::Stop::None;
    bool closeOnUp = false;

    template <typename Handler>
    void onConnected(Handler& handler)
    {
        ++up;
        peer = handler.peer();
        phase = handler.phase();
        if (closeOnUp) {
            (void)handler.close(0);
        }
    }

    template <typename Handler>
    void onDisconnected(Handler& handler, hb::Stop reason)
    {
        ++down;
        peer = handler.peer();
        phase = handler.phase();
        why = reason;
    }
};

struct HbTx : comm::ITxJobOwner {
    base::addr_t peer{0x10};
    hb::Op op = hb::Op::Connect;
    uint16_t conn = 7;
    uint8_t extra = 25;
    comm::TxJob job;
    void* proto = nullptr;

    template <typename Proto>
    explicit HbTx(Proto& protocol)
        : job(*this)
        , proto(&protocol)
        , send(&HbTx::sendAs<Proto>)
    {}

    void onTxReady(comm::TxJob& tx) noexcept override { send(this, tx); }
    void onTxDone(comm::TxJob&) noexcept override {}

private:
    using SendFn = void (*)(HbTx*, comm::TxJob&);
    SendFn send = nullptr;

    template <typename Proto>
    static void sendAs(HbTx* self, comm::TxJob& tx)
    {
        auto* protocol = static_cast<Proto*>(self->proto);
        switch (self->op) {
        case hb::Op::Connect: {
            hb::ConnectPdu pdu{};
            pdu.body.conn.conn = self->conn;
            pdu.body.periodMs = self->extra;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::ConnectAck: {
            hb::ConnectAckPdu pdu{};
            pdu.body.conn = self->conn;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::Busy: {
            hb::BusyPdu pdu{};
            pdu.body.conn = self->conn;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::Ping: {
            hb::PingPdu pdu{};
            pdu.body.conn.conn = self->conn;
            pdu.body.seq = self->extra;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::Pong: {
            hb::PongPdu pdu{};
            pdu.body.conn.conn = self->conn;
            pdu.body.seq = self->extra;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::Disconnect: {
            hb::DisconnectPdu pdu{};
            pdu.body.conn = self->conn;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        case hb::Op::DisconnectAck: {
            hb::DisconnectAckPdu pdu{};
            pdu.body.conn = self->conn;
            (void)protocol->send(tx, pdu, self->peer);
            break;
        }
        }
    }
};

struct Format {
    struct ArpProto;
    struct HbProto;
    using ArpWire = BaseProtocol<Port, ArpProto>;
    using HbWire = BaseProtocol<Port, HbProto>;
    struct ArpProto : arp::ArpProtocol<ArpWire, Note> {
        using arp::ArpProtocol<ArpWire, Note>::ArpProtocol;
    };
    struct HbProto : hb::HbProtocol<HbWire, Watch, 2> {
        using hb::HbProtocol<HbWire, Watch, 2>::HbProtocol;
    };

    comm::ServiceManager services;
    Port port;
    Name name{};
    Note note;
    Watch watch;
    ArpWire arpBase;
    ArpProto arp;
    HbWire hbBase;
    HbProto heart;

    Format()
        : arpBase(port, arp)
        , arp(services, arpBase, note, name)
        , hbBase(port, heart)
        , heart(services, hbBase, watch)
    {}

    ~Format()
    {
        arp.stop();
        heart.stop();
        (void)port.close();
    }
};

void testFormats()
{
    static_assert(std::is_polymorphic<Format::ArpProto>::value, "arp is a service");
    static_assert(std::is_polymorphic<Format::HbProto>::value, "hb is a service");
    static_assert(!std::is_polymorphic<Format::ArpWire>::value, "base stays concrete");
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

    Format box;
    check(box.arpBase.address() == base::addr_t::kNone, "address starts empty");
    check(!box.arpBase.setAddress(base::addr_t::kBroadcast), "broadcast address rejected");
    check(!box.arpBase.setAddress(base::addr_t{0x80}), "wide address rejected");
    check(box.arpBase.setAddress(base::addr_t::kNone), "none address stored");
    check(box.arpBase.setAddress(base::addr_t{0x01}), "unicast address stored");
    check(box.arpBase.address() == base::addr_t{0x01}, "address reads back");
    fillName(box.name, "NODE0001");
    box.arp.start();
    Name query{};
    fillName(query, "OTHER001");
    check(!box.arp.resolve(query, 0, 0), "zero timeout rejected");
    check(box.arp.resolve(query, 0, 50), "req queued");
    box.port.tick(box.arpBase, 0);
    check(box.port.bits(0) == arp::kFrameBits, "req width");
    check(box.port.complete(0, true), "req complete");
    box.port.tick(box.arpBase, 0);

    uint8_t raw[16]{};
    std::size_t len = 0;
    const base::Route bcast{base::addr_t::kBroadcast, base::addr_t{0x10}};
    check(putArp(raw, sizeof raw, len, bcast, arp::Op::Req, box.name), "local req encode");
    check(box.port.inject(raw, len), "inject local req");
    box.port.tick(box.arpBase, 1);
    const uint8_t repImage[] = {0xFF, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    checkBytes(box.port.data(0), box.port.size(0), repImage, sizeof repImage, "rep image");
    check(box.port.complete(0, true), "rep complete");
    box.port.tick(box.arpBase, 1);

    check(box.arpBase.setAddress(base::addr_t::kNone), "clear address");
    check(!box.arp.resolve(query, 2, 50), "arp without address rejected");
    check(box.arpBase.setAddress(base::addr_t{0x01}), "restore address");

    Name full{};
    fillName(full, "ABCDEFGH");
    const int before = box.note.resolved;
    check(putArp(raw, sizeof raw, len, bcast, static_cast<arp::Op>(2), full), "bad op");
    check(box.port.inject(raw, len), "inject bad op");
    check(putArp(raw, sizeof raw, len, base::Route{base::addr_t{0x10}, base::addr_t{0x02}}, arp::Op::Rep, full),
          "uni encode");
    check(box.port.inject(raw, len), "inject uni");
    box.port.tick(box.arpBase, 2);
    check(box.note.resolved == before && box.port.slotJob(0) == nullptr, "bad op and unicast dropped");
    check(putArp(raw, sizeof raw, len, bcast, arp::Op::Rep, full), "trunc source");
    check(box.port.inject(raw, 4), "inject trunc");
    box.port.tick(box.arpBase, 3);
    check(box.note.resolved == before && box.port.slotJob(0) == nullptr, "truncated arp dropped");

    check(box.hbBase.setAddress(base::addr_t{0x01}), "hb own address");
    box.heart.start();
    HbTx htx{box.heart};
    const hb::Op ops[] = {hb::Op::Connect, hb::Op::ConnectAck, hb::Op::Busy, hb::Op::Ping,
                          hb::Op::Pong,     hb::Op::Disconnect, hb::Op::DisconnectAck};
    for (hb::Op op : ops) {
        htx.op = op;
        htx.conn = 7;
        htx.extra = op == hb::Op::Connect ? 25 : 9;
        const bool reply = op == hb::Op::Pong || op == hb::Op::Busy || op == hb::Op::ConnectAck
                           || op == hb::Op::DisconnectAck;
        check(box.hbBase.setAddress(reply ? base::addr_t{0x10} : base::addr_t{0x01}), "hb address");
        htx.peer = reply ? base::addr_t{0x01} : base::addr_t{0x10};
        check(box.heart.requestTx(htx.job), "hb queue");
        box.port.tick(box.hbBase, 0);
        const HbView view = readHb(box.port.data(0), box.port.size(0));
        check(view.ok && view.op.op == op && view.conn == 7, "hb roundtrip");
        const std::size_t expectBits =
            (op == hb::Op::Connect || op == hb::Op::Ping || op == hb::Op::Pong) ? hb::kConnectFrameBits
                                                                                 : hb::kConnFrameBits;
        check(box.port.bits(0) == expectBits, "hb width");
        if (op == hb::Op::Connect) {
            const uint8_t connectImage[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
            checkBytes(box.port.data(0), box.port.size(0), connectImage, sizeof connectImage, "connect image");
        }
        check(box.port.complete(0, true), "hb complete");
        box.port.tick(box.hbBase, 0);
    }
    check(box.hbBase.setAddress(base::addr_t{0x01}), "hb rx address");

    std::size_t bits = 0;
    const base::Route toUs{base::addr_t{0x01}, base::addr_t{0x10}};
    check(putHb(raw, sizeof raw, len, bits, toUs, hb::Op::Connect, 7, 0), "period 0 frame");
    check(box.port.inject(raw, len), "inject period 0");
    box.port.tick(box.hbBase, 4);
    check(box.heart.find(base::addr_t{0x10}) == nullptr && box.port.slotJob(0) == nullptr, "period 0 is not a link");
    check(putHb(raw, sizeof raw, len, bits, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}},
                hb::Op::Connect, 7, 25),
          "hb bcast");
    check(box.port.inject(raw, len), "inject hb bcast");
    check(putHb(raw, sizeof raw, len, bits, toUs, static_cast<hb::Op>(7), 0, 0), "op7");
    check(bits == hb::kReservedFrameBits, "op7 width");
    check(box.port.inject(raw, len), "inject op7");
    box.port.tick(box.hbBase, 5);
    check(box.heart.available() == box.heart.capacity() && box.port.slotJob(0) == nullptr,
          "broadcast and reserved op dropped");
    check(putHb(raw, sizeof raw, len, bits, toUs, hb::Op::Ping, 7, 1), "short ping");
    check(box.port.inject(raw, 4), "inject short ping");
    box.port.tick(box.hbBase, 6);
    check(box.heart.find(base::addr_t{0x10}) == nullptr && box.port.slotJob(0) == nullptr, "short hb dropped");
}

struct Stack {
    static constexpr std::size_t kHbCap = 2;
    using Base = BaseProtocol<Port, Stack>;
    using Arp = arp::ArpProtocol<Base, Stack>;
    using Heart = hb::HbProtocol<Base, Stack, kHbCap>;

    comm::ServiceManager services;
    Port port;
    Name name{};
    Base base;
    Arp arp;
    Heart heart;
    int other = 0;
    int resolved = 0;
    int timeouts = 0;
    int up = 0;
    int down = 0;
    int ticks = 0;
    base::addr_t addr{};
    Name got{};
    hb::Stop why = hb::Stop::None;
    bool closeOnUp = false;

    Stack()
        : base(port, *this)
        , arp(services, base, *this, name)
        , heart(services, base, *this)
    {
        check(base.setAddress(base::addr_t{0x01}), "node address");
        fillName(name, "NODE0001");
        arp.start();
        heart.start();
    }

    ~Stack()
    {
        arp.stop();
        heart.stop();
        (void)port.close();
    }

    void onReceive(const base::Header& header, bitsery::custom::Reader& reader, MISC::time_t now)
    {
        switch (header.proto) {
        case base::Proto::Arp:
            arp.onReceive(header, reader, now);
            break;
        case base::Proto::HeartBeat:
            heart.onReceive(header, reader, now);
            break;
        default:
            ++other;
            break;
        }
    }

    void onResolved(base::addr_t address, const Name& query)
    {
        ++resolved;
        addr = address;
        got = query;
    }

    void onResolveTimeout(const Name& query)
    {
        ++timeouts;
        got = query;
    }

    void onConnected(Heart::Handler& handler)
    {
        ++up;
        addr = handler.peer();
        if (closeOnUp) {
            (void)handler.close(0);
        }
    }

    void onDisconnected(Heart::Handler& handler, hb::Stop reason)
    {
        ++down;
        addr = handler.peer();
        why = reason;
        (void)handler;
    }
};

void step(Stack& stack, MISC::time_t now)
{
    stack.port.tick(stack.base, now);
    stack.services.tick(now);
    ++stack.ticks;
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

struct Probe : comm::IService {
    int ticks = 0;
    explicit Probe(comm::ServiceManager& manager)
        : comm::IService(&manager)
    {}
    void tick(MISC::time_t) noexcept override { ++ticks; }
    const char* name() const noexcept override { return "probe"; }
};

void testArp()
{
    Stack stack;
    Name query{};
    fillName(query, "OTHER001");
    check(!stack.arp.isResolving(), "idle search");
    check(stack.arp.resolve(query, 0, 50), "resolve starts");
    check(stack.arp.isResolving(), "one search");
    check(!stack.arp.resolve(query, 0, 50), "second resolve waits");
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
    check(hdr.prio == base::Priority::Low && hdr.route.src == stack.base.address(), "req uses base address");

    uint8_t raw[16]{};
    const base::Route fromPeer{base::addr_t::kBroadcast, base::addr_t{0x10}};
    Name other{};
    fillName(other, "OTHER002");
    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Rep, other), "foreign rep");
    check(stack.port.inject(raw, len), "inject foreign rep");
    step(stack, 10);
    check(stack.arp.isResolving() && stack.resolved == 1 && sameName(stack.got, other), "unmatched rep still notifies");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Rep, query), "answer encode");
    check(stack.port.inject(raw, len), "inject answer");
    step(stack, 10);
    check(!stack.arp.isResolving() && stack.resolved == 2, "search completed");
    check(stack.addr == base::addr_t{0x10} && sameName(stack.got, query), "mapping notified");

    check(stack.arp.resolve(other, 20, 50), "second search");
    step(stack, 20);
    check(takeSlot(stack, 20, got, len, bits), "second req sent");
    step(stack, 69);
    check(stack.arp.isResolving() && stack.timeouts == 0, "before timeout");
    step(stack, 70);
    check(!stack.arp.isResolving() && stack.timeouts == 1 && sameName(stack.got, other), "search timeout");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Rep, other), "late rep");
    check(stack.port.inject(raw, len), "inject late");
    step(stack, 71);
    check(stack.resolved == 3 && !stack.arp.isResolving(), "unsolicited rep notifies");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, stack.name), "local req");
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
    check(ah.op == arp::Op::Rep && sameName(ah.name, stack.name) && hdr.route.src == stack.base.address(), "rep snapshot");
    check(stack.port.slotJob(0) == nullptr, "foreign req adds no second job");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, stack.name), "queued req");
    check(stack.port.inject(raw, len), "inject queued");
    check(stack.port.inject(raw, len), "coalesce second req");
    step(stack, 90);
    check(takeSlot(stack, 90, got, len, bits), "coalesced rep");
    check(stack.port.slotJob(0) == nullptr, "queued repeat adds nothing");

    check(putArp(raw, sizeof raw, len, fromPeer, arp::Op::Req, stack.name), "active req");
    check(stack.port.inject(raw, len), "inject active");
    step(stack, 91);
    check(stack.port.slotJob(0) != nullptr, "rep active");
    check(stack.port.inject(raw, len), "req during active rep");
    step(stack, 92);
    check(takeSlot(stack, 92, got, len, bits), "first rep finishes");
    check(stack.port.slotJob(0) != nullptr, "one rep follows the active transmission");
    check(takeSlot(stack, 92, got, len, bits), "follow-up rep done");
}

void testHb()
{
    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    0),
              "bad period");
        check(stack.port.inject(raw, len), "inject bad period");
        step(stack, 0);
        check(stack.heart.available() == stack.heart.capacity() && stack.port.slotJob(0) == nullptr, "no context");

        check(putHb(raw, sizeof raw, len, bits, base::Route{base::addr_t{0x02}, base::addr_t{0x10}}, hb::Op::Connect, 1,
                    25),
              "wrong dst");
        check(stack.port.inject(raw, len), "inject wrong dst");
        step(stack, 0);
        check(stack.up == 0 && stack.heart.find(base::addr_t{0x10}) == nullptr, "foreign destination ignored");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 1,
                    25),
              "slave a");
        check(stack.port.inject(raw, len), "inject a");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x11}}, hb::Op::Connect, 2,
                    25),
              "slave b");
        check(stack.port.inject(raw, len), "inject b");
        step(stack, 0);
        auto* slotA = stack.heart.find(base::addr_t{0x10});
        auto* slotB = stack.heart.find(base::addr_t{0x11});
        check(slotA != nullptr && slotB != nullptr && slotA != slotB, "two handlers");
        check(stack.up == 1 && slotA->phase() == hb::Phase::Up, "first ack accepted in this step");
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "ack a");
        check(takeSlot(stack, 0, got, len, bits), "ack b");
        check(stack.up == 2, "both slaves notified after their ack");
        check(slotA->phase() == hb::Phase::Up && slotA->role() == hb::Role::Slave && slotA->conn() == 1, "handler a");
        check(slotB->phase() == hb::Phase::Up && slotB->peer() == base::addr_t{0x11} && slotB->conn() == 2, "handler b");
        const Stack& frozen = stack;
        check(frozen.heart.find(base::addr_t{0x10}) == slotA, "const find");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Ping, 9, 3),
              "wrong conn");
        check(stack.port.inject(raw, len), "inject wrong conn");
        step(stack, 10);
        check(stack.port.slotJob(0) == nullptr && slotA->phase() == hb::Phase::Up, "wrong conn is not a ping");

        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Ping, 1, 3),
              "ping a");
        check(stack.port.inject(raw, len), "inject ping a");
        step(stack, 20);
        check(takeSlot(stack, 20, got, len, bits), "pong a");
        const HbView pong = readHb(got, len);
        check(pong.ok && pong.op.op == hb::Op::Pong && pong.conn == 1 && pong.extra == 3, "pong of a");
        check(slotB->phase() == hb::Phase::Up && slotB->reason() == hb::Stop::None, "b not touched by a");

        step(stack, 74);
        check(slotA->phase() == hb::Phase::Up && slotB->phase() == hb::Phase::Up, "inside b window");
        step(stack, 75);
        check(slotB->phase() == hb::Phase::Idle && slotB->reason() == hb::Stop::Lost, "b lost on its own clock");
        check(stack.heart.find(base::addr_t{0x11}) == nullptr, "lost peer is not findable");
        check(slotA->phase() == hb::Phase::Up, "a kept by its ping");
        step(stack, 94);
        check(slotA->phase() == hb::Phase::Up, "a still inside its window");
        step(stack, 95);
        check(slotA->phase() == hb::Phase::Idle && slotA->reason() == hb::Stop::Lost, "a loses later");
        check(stack.down == 2, "each loss notified once");
    }

    {
        Stack stack;
        check(stack.heart.connect(stack.base.address(), 7, 25, 0) == nullptr, "self rejected");
        check(stack.heart.connect(base::addr_t{0x10}, 7, 0, 0) == nullptr, "period 0 rejected");
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        check(master != nullptr && master->role() == hb::Role::Master && master->phase() == hb::Phase::Connecting,
              "master slot");
        check(stack.up == 0, "queued connect is not a link");
        check(stack.heart.connect(base::addr_t{0x10}, 8, 25, 0) == nullptr, "same peer waits");
        check(stack.heart.available() == 1, "one slot taken");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "master connect");
        const uint8_t connectImage[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
        checkBytes(got, len, connectImage, sizeof connectImage, "service connect image");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "ack");
        check(stack.port.inject(raw, len), "inject ack");
        step(stack, 0);
        check(master->phase() == hb::Phase::Up && stack.up == 1 && stack.addr == base::addr_t{0x10}, "master up");
        check(stack.port.slotJob(0) == nullptr, "ping waits one period");

        step(stack, 25);
        check(stack.port.slotJob(0) == nullptr, "timer arms the ping, transport sends it next");
        step(stack, 25);
        check(takeSlot(stack, 25, got, len, bits), "ping out");
        const HbView ping = readHb(got, len);
        check(ping.ok && ping.op.op == hb::Op::Ping && ping.extra == 0, "transmitted seq");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Pong, 7, 9),
              "wrong pong");
        check(stack.port.inject(raw, len), "inject wrong pong");
        step(stack, 25);
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Pong, 7,
                    ping.extra),
              "good pong");
        check(stack.port.inject(raw, len), "inject good pong");
        step(stack, 25);
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Pong, 7,
                    ping.extra),
              "repeat pong");
        check(stack.port.inject(raw, len), "inject repeat pong");
        step(stack, 90);
        step(stack, 25 + 75u - 1u);
        check(master->phase() == hb::Phase::Up, "pong holds the link");
        step(stack, 25 + 75u);
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Lost, "master silence");
        check(stack.down == 1 && stack.why == hb::Stop::Lost, "loss notified");
        if (stack.port.slotJob(0) != nullptr) {
            check(takeSlot(stack, 100, got, len, bits), "late ping finishes");
        }
        check(!master->txBusy() && master->isAvailable(), "master job idle");
    }

    {
        Stack stack;
        check(stack.heart.connect(base::addr_t{0x10}, 7, 25, 0) != nullptr, "refuse open");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "refuse connect out");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "refuse ack");
        check(stack.port.inject(raw, len), "inject refuse ack");
        step(stack, 0);
        step(stack, 25);
        stack.port.refuseNext();
        step(stack, 25);
        auto* master = stack.heart.find(base::addr_t{0x10});
        check(master != nullptr && master->phase() == hb::Phase::Up, "rejected ping is not acceptance");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Pong, 7, 0),
              "pong of unsent");
        check(stack.port.inject(raw, len), "inject unsent pong");
        step(stack, 25);
        step(stack, 75);
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Lost, "loss follows the ack");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        check(master != nullptr, "busy open");
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "busy connect out");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Busy, 7, 0),
              "busy frame");
        check(stack.port.inject(raw, len), "inject busy");
        step(stack, 1);
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Busy, "busy frees the master");
        check(stack.up == 0 && stack.down == 1 && stack.why == hb::Stop::Busy, "failed connect is disconnect");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        step(stack, 0);
        check(stack.port.complete(0, false), "connect transmit failed");
        stack.port.tick(stack.base, 0);
        (void)master;
        check(stack.down == 1 && stack.why == hb::Stop::Lost && stack.up == 0, "failed send notifies");
        check(stack.heart.find(base::addr_t{0x10}) == nullptr, "failed master released");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "close connect");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "close ack");
        check(stack.port.inject(raw, len), "inject close ack");
        step(stack, 0);
        check(master->close(5), "local close");
        step(stack, 5);
        check(takeSlot(stack, 5, got, len, bits), "disconnect out");
        check(readHb(got, len).op.op == hb::Op::Disconnect, "disconnect op");
        check(master->phase() == hb::Phase::Closing && stack.down == 0, "wait for the peer ack");
        check(master->close(5), "second close is the same close");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}},
                    hb::Op::DisconnectAck, 7, 0),
              "dack");
        check(stack.port.inject(raw, len), "inject dack");
        step(stack, 6);
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Closed, "master closed");
        check(stack.down == 1 && stack.why == hb::Stop::Closed, "close notified");
    }

    {
        Stack stack;
        stack.closeOnUp = true;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "reenter connect");
        check(stack.port.inject(raw, len), "inject reenter");
        step(stack, 0);
        auto* slave = stack.heart.find(base::addr_t{0x10});
        check(slave != nullptr && slave->phase() == hb::Phase::Closing && stack.up == 1 && stack.down == 0,
              "close from onConnected waits for the ack job");
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "ack still the accepted frame");
        check(readHb(got, len).op.op == hb::Op::ConnectAck, "ack was not rewritten");
        check(takeSlot(stack, 0, got, len, bits), "disconnect follows the ack");
        check(readHb(got, len).op.op == hb::Op::Disconnect, "local close after ack");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "peer connect");
        check(stack.port.inject(raw, len), "inject peer");
        step(stack, 0);
        auto* slave = stack.heart.find(base::addr_t{0x10});
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "peer ack");
        check(slave->phase() == hb::Phase::Up && stack.up == 1, "slave up after ack send");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "repeat connect");
        check(stack.port.inject(raw, len), "inject repeat");
        step(stack, 5);
        check(takeSlot(stack, 5, got, len, bits), "repeat ack");
        check(readHb(got, len).op.op == hb::Op::ConnectAck && slave->conn() == 4 && stack.up == 1, "same conn stays");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 8,
                    25),
              "other conn");
        check(stack.port.inject(raw, len), "inject other conn");
        step(stack, 6);
        check(takeSlot(stack, 6, got, len, bits), "busy for other conn");
        check(readHb(got, len).op.op == hb::Op::Busy && slave->phase() == hb::Phase::Up, "old link remains");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Disconnect,
                    4, 0),
              "remote disc");
        check(stack.port.inject(raw, len), "inject remote disc");
        step(stack, 7);
        check(takeSlot(stack, 7, got, len, bits), "disc ack");
        check(readHb(got, len).op.op == hb::Op::DisconnectAck && slave->reason() == hb::Stop::Closed, "slave closed");
        check(stack.down == 1 && stack.why == hb::Stop::Closed, "remote close notified");
    }
}

void testEdges()
{
    {
        Stack stack;
        Name query{};
        fillName(query, "OTHER001");
        check(stack.arp.resolve(query, 0, 50), "edge resolve");
        step(stack, 0);
        check(stack.arp.isResolving(), "req is on the wire");
        uint8_t raw[16]{};
        std::size_t len = 0;
        check(putArp(raw, sizeof raw, len, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}}, arp::Op::Rep, query),
              "early rep");
        check(stack.port.inject(raw, len), "inject early rep");
        step(stack, 1);
        check(!stack.arp.isResolving() && stack.resolved == 1, "rep completes before req job");
        check(!stack.arp.resolve(query, 1, 50), "busy req is not a new search");
        uint8_t got[16]{};
        std::size_t bits = 0;
        check(takeSlot(stack, 1, got, len, bits), "old req finishes");
        check(stack.arp.resolve(query, 2, 50), "resolve after the job");
        stack.arp.stop();
        check(!stack.arp.isResolving(), "stop drops the search");
        step(stack, 80);
        check(stack.timeouts == 0, "stopped protocol is not ticked");
    }

    {
        Stack stack;
        check(stack.port.close(), "arp port closed");
        Name query{};
        fillName(query, "OTHER001");
        check(!stack.arp.resolve(query, 0, 50), "closed port rejects resolve");
        check(!stack.arp.isResolving(), "rejected resolve is idle");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        check(putArp(raw, sizeof raw, len, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}}, arp::Op::Req,
                     stack.name),
              "stop rep");
        check(stack.port.inject(raw, len), "inject stop rep");
        step(stack, 0);
        check(stack.port.slotJob(0) != nullptr, "rep is active");
        stack.arp.stop();
        uint8_t got[16]{};
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "active rep finishes");
        check(stack.port.slotJob(0) == nullptr, "stop does not arm a follow-up");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "quiet connect");
        check(stack.port.inject(raw, len), "inject quiet");
        step(stack, 0);
        auto* slave = stack.heart.find(base::addr_t{0x10});
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "quiet ack");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "repeat does not feed the link");
        check(stack.port.inject(raw, len), "inject quiet repeat");
        step(stack, 70);
        check(takeSlot(stack, 70, got, len, bits), "repeat ack still sent");
        check(readHb(got, len).op.op == hb::Op::ConnectAck, "repeat stays ConnectAck");
        step(stack, 74);
        check(slave->phase() == hb::Phase::Up, "repeat is inside the original window");
        step(stack, 75);
        check(slave->phase() == hb::Phase::Idle && slave->reason() == hb::Stop::Lost, "repeat connect is not a heartbeat");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 1,
                    25),
              "ack then ping");
        check(stack.port.inject(raw, len), "inject ack then ping");
        step(stack, 0);
        check(stack.port.slotJob(0) != nullptr, "ack occupies the slot");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Ping, 1, 4),
              "ping behind ack");
        check(stack.port.inject(raw, len), "inject ping behind ack");
        step(stack, 1);
        uint8_t got[16]{};
        check(takeSlot(stack, 1, got, len, bits), "ack leaves first");
        check(readHb(got, len).op.op == hb::Op::ConnectAck, "first frame is ack");
        check(takeSlot(stack, 1, got, len, bits), "pong follows ack");
        const HbView pong = readHb(got, len);
        check(pong.ok && pong.op.op == hb::Op::Pong && pong.extra == 4, "pong kept behind ConnectAck");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "close-over connect");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "close-over ack");
        check(stack.port.inject(raw, len), "inject close-over ack");
        step(stack, 0);
        step(stack, 25);
        step(stack, 25);
        check(stack.port.slotJob(0) != nullptr, "ping is active");
        check(master->close(25), "close while ping is active");
        check(takeSlot(stack, 25, got, len, bits), "active ping still finishes");
        check(readHb(got, len).op.op == hb::Op::Ping, "ping was not replaced");
        check(takeSlot(stack, 25, got, len, bits), "disconnect follows the ping");
        check(readHb(got, len).op.op == hb::Op::Disconnect, "disconnect was kept");
        check(master->phase() == hb::Phase::Closing, "local close still waits");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Disconnect,
                    7, 0),
              "peer also closes");
        check(stack.port.inject(raw, len), "inject peer disconnect");
        step(stack, 26);
        check(takeSlot(stack, 26, got, len, bits), "ack of the peer close");
        check(readHb(got, len).op.op == hb::Op::DisconnectAck, "simultaneous close answers");
    }

    {
        Stack stack;
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Connect, 4,
                    25),
              "reuse connect");
        check(stack.port.inject(raw, len), "inject reuse");
        step(stack, 0);
        auto* slave = stack.heart.find(base::addr_t{0x10});
        check(slave != nullptr && !slave->isAvailable(), "live handler is not free");
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "reuse ack");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::Disconnect,
                    4, 0),
              "reuse disc");
        check(stack.port.inject(raw, len), "inject reuse disc");
        step(stack, 1);
        check(!slave->isAvailable() && slave->peer() == base::addr_t{0x10}, "ack still owns the handler");
        auto* other = stack.heart.connect(base::addr_t{0x11}, 9, 25, 1);
        check(other != nullptr && other != slave && other->peer() == base::addr_t{0x11}, "other peer uses the second handler");
        check(slave->conn() == 4, "old conn stays");
        check(takeSlot(stack, 1, got, len, bits), "finish disconnect ack");
        check(slave->isAvailable() && slave->reason() == hb::Stop::Closed, "handler reusable after ack");
        check(stack.heart.connect(base::addr_t{0x10}, 5, 25, 1) == slave, "same slot can be a new connection");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 1, 25, 0);
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x11}}, hb::Op::Connect, 2,
                    25),
              "fill b");
        check(stack.port.inject(raw, len), "inject fill");
        step(stack, 0);
        uint8_t got[16]{};
        check(takeSlot(stack, 0, got, len, bits), "drain connect");
        check(takeSlot(stack, 0, got, len, bits), "drain ack");
        check(master->phase() == hb::Phase::Connecting && stack.heart.find(base::addr_t{0x11})->phase() == hb::Phase::Up,
              "both held");
        check(stack.heart.available() == 0, "pool empty");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x12}}, hb::Op::Connect, 3,
                    25),
              "third");
        check(stack.port.inject(raw, len), "inject third");
        step(stack, 1);
        check(stack.port.slotJob(0) != nullptr, "busy occupies the slot");
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x13}}, hb::Op::Connect, 4,
                    25),
              "fourth");
        check(stack.port.inject(raw, len), "inject fourth while busy is active");
        step(stack, 2);
        check(takeSlot(stack, 2, got, len, bits), "only the first busy is sent");
        const HbView busy = readHb(got, len);
        check(busy.ok && busy.op.op == hb::Op::Busy && busy.conn == 3, "busy to the new peer");
        check(stack.port.slotJob(0) == nullptr, "extra busy is dropped");
        check(master->conn() == 1 && stack.heart.find(base::addr_t{0x11})->conn() == 2, "existing conns stay");
    }

    {
        Stack stack;
        check(stack.port.close(), "session close");
        check(stack.heart.connect(base::addr_t{0x10}, 1, 25, 0) == nullptr, "closed transport");
        check(stack.heart.available() == stack.heart.capacity(), "no job on closed port");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 3, 25, 0);
        check(master->txBusy() && !master->isAvailable(), "stop sees the queued connect");
        stack.heart.stop();
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Closed, "stop ends the link");
        check(stack.down == 1 && stack.why == hb::Stop::Closed, "stop notifies");
        step(stack, 1);
        check(stack.port.slotJob(0) == nullptr && master->isAvailable(), "queued connect was cancelled");
        uint8_t raw[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x12}}, hb::Op::Connect, 1,
                    25),
              "stopped connect");
        check(stack.port.inject(raw, len), "inject stopped");
        step(stack, 2);
        check(stack.heart.available() == stack.heart.capacity() && stack.port.slotJob(0) == nullptr,
              "stopped protocol does not answer");
        stack.heart.start();
        check(stack.heart.connect(base::addr_t{0x10}, 3, 25, 2) != nullptr, "start allows a new connect");
    }

    {
        Stack stack;
        auto* master = stack.heart.connect(base::addr_t{0x10}, 7, 25, 0);
        step(stack, 0);
        uint8_t got[16]{};
        std::size_t len = 0;
        std::size_t bits = 0;
        check(takeSlot(stack, 0, got, len, bits), "silence connect");
        uint8_t raw[16]{};
        check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x10}}, hb::Op::ConnectAck,
                    7, 0),
              "silence ack");
        check(stack.port.inject(raw, len), "inject silence ack");
        step(stack, 0);
        step(stack, 75);
        check(master->phase() == hb::Phase::Idle && master->reason() == hb::Stop::Lost && !master->txBusy(),
              "deadline does not send a ping");
    }
}

void testClock()
{
    comm::ServiceManager manager;
    {
        Probe first{manager};
        Probe second{manager};
        manager.tick(5);
        check(first.ticks == 0 && second.ticks == 0, "stopped services skip tick");
        first.start();
        manager.tick(7);
        check(first.ticks == 1 && second.ticks == 0, "one clock, running only");
        first.stop();
        manager.tick(8);
        check(first.ticks == 1 && !first.isRunning(), "stop ends ticks");
    }
    manager.tick(9);

    Stack stack;
    check(std::strcmp(stack.arp.name(), "arp") == 0 && std::strcmp(stack.heart.name(), "heartbeat") == 0, "names");
    check(stack.arp.isRunning() && stack.heart.isRunning(), "protocols registered and started");
    Probe probe{stack.services};
    probe.start();
    const int before = stack.ticks;
    step(stack, 3);
    check(probe.ticks == 1 && stack.ticks == before + 1, "one service pass per step");
}

void testComposition()
{
    static_assert(Stack::kHbCap == 2u, "fixed hb capacity");
    Stack stack;
    uint8_t raw[16]{};
    std::size_t len = 0;
    std::size_t bits = 0;
    Name seen{};
    fillName(seen, "NODE0001");
    check(putArp(raw, sizeof raw, len, base::Route{base::addr_t::kBroadcast, base::addr_t{0x10}}, arp::Op::Rep, seen),
          "comp arp");
    check(stack.port.inject(raw, len), "inject comp arp");
    check(putHb(raw, sizeof raw, len, bits, base::Route{stack.base.address(), base::addr_t{0x11}}, hb::Op::Connect, 6, 25),
          "comp hb");
    check(stack.port.inject(raw, len), "inject comp hb");
    step(stack, 0);
    check(stack.resolved == 1 && stack.addr == base::addr_t{0x11}, "dispatcher delivers both");
    check(stack.up == 1 && stack.heart.find(base::addr_t{0x11})->conn() == 6, "dispatcher hb");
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
    check(stack.other == 1 && stack.resolved == 1 && stack.heart.find(base::addr_t{0x11})->phase() == hb::Phase::Up,
          "ncp left alone");
}

} // namespace

int main()
{
    testFormats();
    testClock();
    testArp();
    testHb();
    testEdges();
    testComposition();
    if (g_fail != 0) {
        std::cerr << g_fail << " failed\n";
        return 1;
    }
    std::cout << "OK proto\n";
    return 0;
}
