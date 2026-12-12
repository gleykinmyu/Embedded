/**
 * Host-проверка BaseProtocol — сквозного сервиса датаграмм SMCP (задача T3).
 *
 * Узел: MockTransport → BaseProtocol → два верхних (Arp, HeartBeat) со своими каналами.
 * Шаг узла — transport.tick, затем base.tick (R28). Кадры подаёт тест через inject.
 */

#include <cstdint>
#include <cstring>
#include <iostream>

#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/proto/arp/header.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"

namespace base = smcp::proto::base;
namespace arp = smcp::proto::arp;
namespace hb = smcp::proto::hb;
using comm::Priority;
using comm::TxChannel;

using comm::TxResult;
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

using Wire = comm::MockTransport<1>;
using BaseT = smcp::proto::BaseProtocol<Wire>;

static_assert(comm::IsService<BaseT>::value, "Base is a service");
static_assert(BaseT::kPayloadBits == 74u, "Base budget");
static_assert(std::is_same_v<BaseT::Meta, base::Meta>, "Base meta");
static_assert(std::is_same_v<BaseT::Upper, comm::IProto<BaseT>>, "Base upper");

constexpr base::addr_t kSelf{0x01};
constexpr base::addr_t kPeer{0x10};

void fillName(Name& name, const char* text)
{
    for (char& ch : name.text) {
        ch = 0;
    }
    for (std::size_t i = 0; text[i] != 0 && i < smcp::proto::kNodeNameLen; ++i) {
        name.text[i] = text[i];
    }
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

/** Верхний протокол с одним каналом: пишет pdu по txMeta, считает приём и события. */
template <base::Proto Key, class Pdu>
struct Upper : comm::Proto<BaseT, Key> {
    Upper(BaseT& b, Priority prio)
        : comm::Proto<BaseT, Key>(b)
    {
        setPriority(prio);
    }

    Priority priority;
    void setPriority(Priority prio) { priority = prio; }
    void request() { this->require(priority); }
    BaseT& baseService() { return this->_lower; }

    Pdu pdu{};
    base::Meta txMeta{};
    int writes = 0;
    int dones = 0;
    TxResult last = TxResult::NotSent;

    int rx = 0;
    bool rxOk = false;
    base::Meta rxMeta{};
    Pdu rxPdu{};

    int ups = 0;
    int downs = 0;

    void onWrite(MISC::time_t) override
    {
        ++writes;
        this->send(txMeta, pdu);
    }

    void onDone(uintptr_t, TxResult result) override
    {
        ++dones;
        last = result;
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, MISC::time_t) override
    {
        ++rx;
        rxMeta = meta;
        reader.object(rxPdu);
        rxOk = reader.adapter().error() == bitsery::ReaderError::NoError;
    }

    void onEvent(base::Event event) override
    {
        if (event == base::Event::Up) {
            ++ups;
        } else {
            ++downs;
        }
    }

    [[nodiscard]] int events() const noexcept { return ups + downs; }
};

using ArpUpper = Upper<base::Proto::Arp, arp::Header>;
using HbUpper = Upper<base::Proto::HeartBeat, hb::ConnectPdu>;

struct Node {
    Node()
        : base(wire)
        , ctl(base)
        , arpUp(base, Priority::Low)
        , hbUp(base, Priority::Max)
    {}

    ~Node() { (void)wire.close(); }

    void tick(MISC::time_t now)
    {
        wire.tick(now);
        base.tick(now);
    }

    /** Линк поднят, адрес назначен, Up доставлен. */
    void ready(base::addr_t addr = kSelf)
    {
        check(ctl.setAddress(addr), "set address");
        tick(0);
        check(arpUp.baseService().isReady(), "ready");
    }

    Wire wire;
    BaseT base;
    BaseT::Control ctl;
    ArpUpper arpUp;
    HbUpper hbUp;
};

template <class Pdu>
bool inject(Node& n, base::Route route, base::Proto proto, const Pdu& pdu)
{
    base::Header hdr{};
    hdr.prio = base::Priority::Mid;
    hdr.route = route;
    hdr.proto = proto;
    const comm::Frame frame{hdr, pdu};
    uint8_t raw[Wire::kCap]{};
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{raw, sizeof raw}};
    writer.object(frame);
    if (writer.adapter().error() != bitsery::custom::msb::WriteError::NoError) {
        return false;
    }
    return n.wire.inject(raw, writer.adapter().writtenBytesCount());
}

void testRegistration()
{
    Wire wire;
    BaseT baseLayer(wire);
    HbUpper heartbeat(baseLayer, Priority::Max);
    {
        ArpUpper arp(baseLayer, Priority::Low);
        BaseT::Upper* endpoints[] = {&arp, &heartbeat};
        check(endpoints[0]->protoId() == base::Proto::Arp &&
              endpoints[1]->protoId() == base::Proto::HeartBeat, "shared typed endpoints");
        arp.request();
    }
    check(wire.idle(), "detach unlinks pending request");
    ArpUpper replacement(baseLayer, Priority::Low);
    BaseT::Control control(baseLayer);
    check(control.setAddress(kSelf), "address for replacement");
    wire.tick(0);
    baseLayer.tick(0);
    check(replacement.ups == 1 && heartbeat.ups == 1, "registration reused");
}

void testFrameImage()
{
    Node n;
    n.ready();
    n.arpUp.pdu.op = arp::Op::Rep;
    fillName(n.arpUp.pdu.name, "NODE0001");
    n.arpUp.txMeta.peer = base::addr_t::kBroadcast;
    n.arpUp.request();
    n.tick(1);
    check(n.wire.bits(0) == arp::kFrameBits, "arp frame width");
    const uint8_t repImage[] = {0xFF, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    checkBytes(n.wire.data(0), n.wire.size(0), repImage, sizeof repImage, "arp rep image, prio Low");
    check(n.wire.complete(0, true), "arp complete");
    n.tick(2);
    check(n.arpUp.dones == 1 && n.arpUp.last == TxResult::Sent, "arp done from transport");

    n.arpUp.setPriority(Priority::Max);
    n.arpUp.request();
    n.tick(3);
    check(n.wire.data(0)[0] == 0x3F && n.wire.data(0)[1] == 0x81, "arp prio Max from channel");
    check(n.wire.complete(0, true), "arp max complete");
    n.tick(4);

    n.hbUp.pdu.body.conn.conn = 7;
    n.hbUp.pdu.body.periodMs = 25;
    n.hbUp.txMeta.peer = kPeer;
    n.hbUp.request();
    n.tick(5);
    check(n.wire.bits(0) == hb::kConnectFrameBits, "hb frame width");
    const uint8_t connectImage[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
    checkBytes(n.wire.data(0), n.wire.size(0), connectImage, sizeof connectImage, "hb connect image, prio Max");
    check(n.wire.complete(0, true), "hb complete");
    n.tick(6);
    check(n.hbUp.dones == 1 && n.wire.transmitted() == 3u, "three frames");
}

void testReceive()
{
    Node n;
    n.ready();
    Name name{};
    fillName(name, "ABC");
    arp::Header ah{};
    ah.op = arp::Op::Req;
    ah.name = name;
    hb::ConnectPdu cp{};
    cp.body.conn.conn = 0x1234;

    check(inject(n, base::Route{kSelf, kPeer}, base::Proto::HeartBeat, cp), "inject hb to me");
    check(inject(n, base::Route{base::addr_t::kBroadcast, base::addr_t{0x22}}, base::Proto::Arp, ah),
          "inject arp broadcast");
    n.tick(1);
    check(n.hbUp.rx == 1 && n.hbUp.rxOk && n.hbUp.rxPdu.body.conn.conn == 0x1234, "hb delivered by proto");
    check(n.hbUp.rxMeta.peer == kPeer && !n.hbUp.rxMeta.broadcast && n.hbUp.rxMeta.forMe, "unicast meta");
    check(n.arpUp.rx == 1 && n.arpUp.rxOk && std::memcmp(n.arpUp.rxPdu.name.text, name.text, 8) == 0,
          "arp delivered by proto");
    check(n.arpUp.rxMeta.peer == base::addr_t{0x22} && n.arpUp.rxMeta.broadcast && n.arpUp.rxMeta.forMe,
          "broadcast meta");

    check(inject(n, base::Route{base::addr_t{0x22}, kPeer}, base::Proto::HeartBeat, cp), "inject hb not me");
    n.tick(2);
    check(n.hbUp.rx == 2 && n.hbUp.rxMeta.peer == kPeer && !n.hbUp.rxMeta.forMe && !n.hbUp.rxMeta.broadcast,
          "frame not for me delivered with forMe=false");

    check(inject(n, base::Route{kSelf, kPeer}, base::Proto::Fault, cp), "inject unknown proto");
    check(inject(n, base::Route{kSelf, kPeer}, static_cast<base::Proto>(6), cp), "inject reserved proto");
    n.tick(3);
    const uint8_t shortFrame[] = {0x08, 0x01};
    check(n.wire.inject(shortFrame, sizeof shortFrame), "inject short");
    n.tick(4);
    check(n.hbUp.rx == 2 && n.arpUp.rx == 1, "unknown proto and short frame dropped");

    n.ctl.setAddress(base::addr_t::kNone);
    check(inject(n, base::Route{base::addr_t::kNone, kPeer}, base::Proto::HeartBeat, cp), "inject dst none");
    n.tick(5);
    check(n.hbUp.rx == 3 && !n.hbUp.rxMeta.forMe, "dst None is not for a node without address");
}

/** Канал запрошен, Write вызван, кадр не ушёл, канал Idle без Done. */
void expectDeclined(Node& n, MISC::time_t now, const char* what)
{
    const std::size_t sent = n.wire.transmitted();
    const int writes = n.hbUp.writes;
    n.hbUp.request();
    n.tick(now);
    n.tick(now + 1);
    check(n.hbUp.writes == writes + 1, what);
    check(n.wire.transmitted() == sent && n.wire.slotChannel(0) == nullptr, what);
    check(!n.hbUp.queued() && n.hbUp.dones == 0, what);
}

void testRefusedTx()
{
    Node n;
    n.tick(0);
    n.hbUp.txMeta.peer = kPeer;
    expectDeclined(n, 1, "address None: not sent");

    n.ready();
    n.ctl.disableTx();
    expectDeclined(n, 3, "tx disabled: not sent");
    n.ctl.enableTx();

    n.hbUp.txMeta.peer = kSelf;
    expectDeclined(n, 5, "peer == self: not sent");
    n.hbUp.txMeta.peer = base::addr_t::kNone;
    expectDeclined(n, 7, "peer None: not sent");
    n.hbUp.txMeta.peer = base::addr_t{0x80};
    expectDeclined(n, 9, "peer out of 7 bits: not sent");

    n.hbUp.txMeta.peer = kPeer;
    n.hbUp.request();
    n.tick(11);
    check(n.wire.transmitted() == 1u && n.wire.slotChannel(0) == &n.hbUp, "valid tx goes after refusals");
}

void testEvents()
{
    Node n;
    check(n.wire.close(), "close before first tick");
    check(n.ctl.setAddress(kSelf), "address while link down");
    n.tick(0);
    check(n.arpUp.events() == 0 && !n.arpUp.baseService().isReady(), "no Up while link down");

    n.wire.open();
    n.wire.tick(1);
    check(n.arpUp.events() == 0, "no event from transport tick");
    n.base.tick(1);
    check(n.arpUp.ups == 1 && n.hbUp.ups == 1, "Up from base tick to all uppers");
    n.tick(2);
    check(n.arpUp.events() == 1, "repeated tick: no event");

    n.ctl.disableTx();
    check(n.arpUp.downs == 0 && !n.arpUp.baseService().isReady(), "no Down inside disableTx");
    n.wire.tick(3);
    check(n.arpUp.downs == 0, "no Down from transport tick");
    n.base.tick(3);
    check(n.arpUp.downs == 1 && n.hbUp.downs == 1, "Down from next base tick");
    n.tick(4);
    check(n.arpUp.events() == 2, "no repeat Down");

    n.ctl.enableTx();
    n.ctl.disableTx();
    n.tick(5);
    check(n.arpUp.events() == 2, "toggle between ticks is not reported");
    n.ctl.enableTx();
    n.tick(6);
    check(n.arpUp.ups == 2, "Up after enableTx");

    check(n.wire.close(), "close");
    check(n.arpUp.downs == 1, "no Down inside close");
    n.tick(7);
    check(n.arpUp.downs == 2 && n.hbUp.downs == 2, "Down on transport close");
    n.wire.open();
    n.tick(8);
    check(n.arpUp.ups == 3, "Up on reopen");

    check(!n.ctl.setAddress(base::addr_t::kBroadcast), "broadcast address rejected");
    check(!n.ctl.setAddress(base::addr_t{0x80}), "wide address rejected");
    check(n.arpUp.baseService().address() == kSelf && n.arpUp.baseService().isReady(), "rejected address changes nothing");
    n.tick(9);
    check(n.arpUp.events() == 5, "rejected address: no event");

    check(n.ctl.setAddress(base::addr_t::kNone), "clear address");
    check(n.arpUp.downs == 2, "no Down inside setAddress");
    n.tick(10);
    check(n.arpUp.downs == 3 && n.arpUp.baseService().address() == base::addr_t::kNone, "Down after address cleared");
    check(n.ctl.setAddress(kPeer), "new unicast address");
    n.tick(11);
    check(n.arpUp.ups == 4 && n.hbUp.baseService().address() == kPeer, "Up with new address");

    check(n.ctl.setAddress(kSelf), "unicast to unicast");
    n.tick(12);
    check(n.arpUp.downs == 4 && n.arpUp.ups == 5 && n.hbUp.downs == 4 && n.hbUp.ups == 5,
          "address move reported as Down then Up");
    n.tick(13);
    check(n.arpUp.events() == 9, "no repeat after move");
}

} // namespace

int main()
{
    testRegistration();
    testFrameImage();
    testReceive();
    testRefusedTx();
    testEvents();
    std::cout << "sizeof host Base=" << sizeof(BaseT) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK base\n";
    return 0;
}
