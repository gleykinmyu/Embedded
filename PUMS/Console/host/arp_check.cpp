/**
 * Host-проверка ArpProtocol — поиск имени и ответ своим именем (задача T4).
 *
 * Узел: MockTransport → BaseProtocol → ArpProtocol. Шаг узла — transport.tick,
 * base.tick, arp.tick (R28). Кадры подаёт тест через inject или перекачивает pump
 * между двумя узлами. Образы кадров — из host/proto_check.cpp.
 */

#include <cstdint>
#include <cstring>
#include <iostream>

#include "bitsery/custom/serializer.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "smcp/new_smcp/proto/arp/protocol.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"

namespace base = smcp::proto::base;
namespace arp = smcp::proto::arp;
using arp::Resolve;
using comm::Job;
using smcp::proto::Name;
using St = Job::Status;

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
using ArpT = arp::ArpProtocol<BaseT>;

constexpr MISC::time_t kTimeoutMs = 50;
constexpr base::addr_t kSelf{0x01};
constexpr base::addr_t kPeer{0x10};

Name makeName(const char* text)
{
    Name name{};
    for (std::size_t i = 0; text[i] != 0 && i < smcp::proto::kNodeNameLen; ++i) {
        name.text[i] = text[i];
    }
    return name;
}

bool sameName(const Name& a, const Name& b) { return std::memcmp(a.text, b.text, smcp::proto::kNodeNameLen) == 0; }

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

struct Listener : arp::IArpListener {
    int reps = 0;
    Name name{};
    base::addr_t addr{};

    void onRep(const Name& n, base::addr_t a) override
    {
        ++reps;
        name = n;
        addr = a;
    }
};

/** Инициатор: две операции, считает итоги. */
struct Owner : comm::IJobOwner {
    Owner()
    {
        op1.owner = this;
        op2.owner = this;
    }

    Resolve op1;
    Resolve op2;
    int done1 = 0;
    int done2 = 0;

    void onDone(Job& job) noexcept override
    {
        if (&job == &op1) {
            ++done1;
        } else {
            ++done2;
        }
    }
};

struct Node {
    explicit Node(const char* own = "NODE0001")
        : base(wire)
        , ctl(base)
        , name(makeName(own))
        , arp(base, name, listener, kTimeoutMs)
    {}

    ~Node() { (void)wire.close(); }

    void tick(MISC::time_t now)
    {
        wire.tick(now);
        base.tick(now);
        arp.tick(now);
    }

    void ready(base::addr_t own = kSelf, MISC::time_t now = 0)
    {
        addr = own;
        check(ctl.setAddress(own), "set address");
        tick(now);
    }

    void resolve(Resolve& op, const char* what)
    {
        op.name = makeName(what);
        arp.resolve(op);
    }

    [[nodiscard]] bool slotOp(arp::Op op, const Name& n) const
    {
        if (wire.slotChannel(0) == nullptr) {
            return false;
        }
        bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{wire.data(0), wire.size(0)}};
        base::Header hdr{};
        arp::Header ah{};
        reader.object(hdr);
        reader.object(ah);
        return reader.adapter().error() == bitsery::ReaderError::NoError && hdr.proto == base::Proto::Arp
               && hdr.prio == base::Priority::Low && hdr.route.isBroadcast() && hdr.route.src == addr
               && ah.op == op && sameName(ah.name, n);
    }

    Wire wire;
    BaseT base;
    BaseT::Control ctl;
    Name name;
    base::addr_t addr = base::addr_t::kNone;
    Listener listener;
    Owner app;
    ArpT arp;
};

bool inject(Node& n, base::Route route, arp::Op op, const Name& name, std::size_t cut = 0)
{
    base::Header hdr{};
    hdr.prio = base::Priority::Low;
    hdr.route = route;
    hdr.proto = base::Proto::Arp;
    arp::Header ah{};
    ah.op = op;
    ah.name = name;
    const comm::Frame frame{hdr, ah};
    uint8_t raw[Wire::kCap]{};
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{raw, sizeof raw}};
    writer.object(frame);
    if (writer.adapter().error() != bitsery::custom::msb::WriteError::NoError) {
        return false;
    }
    const std::size_t len = writer.adapter().writtenBytesCount();
    return n.wire.inject(raw, cut != 0u ? cut : len);
}

const base::Route kFromPeer{base::addr_t::kBroadcast, kPeer};

/** Кадр из слота from — в приём to (nullptr — потерян); слот завершён Sent. */
bool pump(Node& from, Node* to)
{
    if (from.wire.slotChannel(0) == nullptr) {
        return false;
    }
    if (to != nullptr) {
        check(to->wire.inject(from.wire.data(0), from.wire.size(0)), "pump inject");
    }
    check(from.wire.complete(0, true), "pump complete");
    return true;
}

void testFrameImages()
{
    Node n;
    n.ready();
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "inject own req");
    n.tick(1);
    check(n.wire.bits(0) == arp::kFrameBits, "rep width");
    const uint8_t repImage[] = {0xFF, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    checkBytes(n.wire.data(0), n.wire.size(0), repImage, sizeof repImage, "rep image");
    check(pump(n, nullptr), "rep out");
    n.tick(2);

    Node m("OTHER001");
    m.ready();
    m.resolve(m.app.op1, "NODE0001");
    m.tick(1);
    check(m.wire.bits(0) == arp::kFrameBits, "req width");
    // Образ Rep того же имени с того же адреса с Op = 0: младший бит Op — бит 0x20 байта 3.
    const uint8_t reqImage[] = {0xFF, 0x81, 0x20, 0x02, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    checkBytes(m.wire.data(0), m.wire.size(0), reqImage, sizeof reqImage, "req image");
}

void testResolveOk()
{
    Node a("NODE0001");
    Node b("SERVER01");
    a.ready(kSelf);
    b.ready(kPeer);
    a.resolve(a.app.op1, "SERVER01");
    check(a.app.done1 == 0 && a.app.op1.isBusy(), "no result inside resolve");
    a.tick(1);
    check(a.slotOp(arp::Op::Req, makeName("SERVER01")), "req written");
    check(pump(a, &b), "req out");
    b.tick(2);
    check(b.slotOp(arp::Op::Rep, b.name), "rep answers req");
    check(pump(b, &a), "rep out");
    a.wire.tick(3);
    a.base.tick(3);
    check(a.app.done1 == 0, "result not from transport tick");
    a.arp.tick(3);
    check(a.app.done1 == 1 && a.app.op1.status() == St::Ok && a.app.op1.address() == kPeer
              && a.app.op1.error() == Resolve::Error::None,
          "ok with address");
    check(a.listener.reps == 1 && a.listener.addr == kPeer && sameName(a.listener.name, b.name),
          "requested rep to listener");
    check(b.listener.reps == 0, "req is not a rep");
    a.tick(100);
    check(a.app.done1 == 1, "exactly one result");
    check(inject(a, kFromPeer, arp::Op::Rep, b.name), "repeat rep");
    a.tick(101);
    check(a.app.done1 == 1 && a.listener.reps == 2, "late rep: listener only");
    b.tick(101);
}

void testTimeoutFromWrite()
{
    Node n;
    n.ready();
    n.resolve(n.app.op1, "OTHER001");
    n.tick(0);
    check(n.slotOp(arp::Op::Req, makeName("OTHER001")), "first req");
    n.resolve(n.app.op2, "OTHER002");
    n.tick(1);
    check(n.wire.transmitted() == 1u, "second req waits for the slot");
    n.tick(40);
    check(pump(n, nullptr), "first req lost");
    n.tick(40);
    check(n.slotOp(arp::Op::Req, makeName("OTHER002")), "second req written at 40");
    check(pump(n, nullptr), "second req lost");
    n.tick(49);
    check(n.app.done1 == 0, "before timeout");
    n.tick(50);
    check(n.app.done1 == 1 && n.app.op1.status() == St::Timeout, "first timeout from its write");
    n.tick(89);
    check(n.app.done2 == 0, "second waits from its own write");
    n.tick(90);
    check(n.app.done2 == 1 && n.app.op2.status() == St::Timeout, "second timeout");
    check(n.wire.transmitted() == 2u, "no req retries");
    n.tick(200);
    check(n.app.done1 == 1 && n.app.done2 == 1, "one result each");
}

void testRefusals()
{
    {
        Node n;
        n.tick(0);
        n.resolve(n.app.op1, "OTHER001");
        check(n.app.done1 == 0 && n.app.op1.isBusy(), "no address: no result inside resolve");
        n.tick(1);
        check(n.app.done1 == 1 && n.app.op1.status() == St::Failed
                  && n.app.op1.error() == Resolve::Error::NoAddress,
              "no address: failed on tick");
        check(n.wire.transmitted() == 0u, "no address: no req");
        n.ready(kSelf, 2);
        n.resolve(n.app.op1, "OTHER001");
        n.tick(3);
        check(n.slotOp(arp::Op::Req, makeName("OTHER001")) && n.app.op1.error() == Resolve::Error::None,
              "free op reused after failure");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.ctl.disableTx();
        n.tick(1);
        check(n.app.done1 == 1 && n.app.op1.status() == St::Failed
                  && n.app.op1.error() == Resolve::Error::NoAddress,
              "base declined req: NoAddress");
        check(n.wire.transmitted() == 0u, "declined req not sent");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.tick(1);
        n.resolve(n.app.op2, "OTHER002");
        n.arp.stop();
        check(n.app.done1 == 0 && n.app.done2 == 0, "no result inside stop");
        n.tick(2);
        check(n.app.op1.status() == St::Failed && n.app.op1.error() == Resolve::Error::Stopped,
              "stop: active search");
        check(n.app.op2.status() == St::Failed && n.app.op2.error() == Resolve::Error::Stopped,
              "stop: unwritten search");
        check(pump(n, nullptr), "req in flight completes after stop");
        n.tick(3);
        check(n.wire.slotChannel(0) == nullptr && n.wire.transmitted() == 1u, "stop: second req dropped");
        n.resolve(n.app.op1, "OTHER001");
        check(n.app.done1 == 1, "stopped: no result inside resolve");
        n.tick(4);
        check(n.app.done1 == 2 && n.app.op1.error() == Resolve::Error::Stopped, "resolve after stop");
        check(inject(n, kFromPeer, arp::Op::Req, n.name), "req after stop");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "rep after stop");
        n.arp.announce();
        n.tick(5);
        check(n.wire.transmitted() == 1u && n.listener.reps == 0, "stopped protocol is silent");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.arp.cancel(n.app.op1);
        check(n.app.done1 == 0, "no result inside cancel");
        n.tick(1);
        check(n.app.done1 == 1 && n.app.op1.status() == St::Aborted, "cancel before req");
        check(n.wire.transmitted() == 0u, "cancelled search writes nothing");
        n.resolve(n.app.op1, "OTHER001");
        n.tick(2);
        check(pump(n, nullptr), "req out");
        n.arp.cancel(n.app.op1);
        n.arp.cancel(n.app.op2);
        n.tick(3);
        check(n.app.done1 == 2 && n.app.op1.status() == St::Aborted && n.app.done2 == 0, "cancel after req");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "rep after cancel");
        n.tick(4);
        check(n.app.done1 == 2 && n.listener.reps == 1, "cancelled search ignores rep");
    }
}

void testManySearches()
{
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.resolve(n.app.op2, "OTHER001");
        n.tick(1);
        check(n.slotOp(arp::Op::Req, makeName("OTHER001")), "one req");
        check(pump(n, nullptr), "req out");
        n.tick(2);
        check(n.wire.transmitted() == 1u, "same name: one req for both");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "rep");
        n.tick(3);
        check(n.app.done1 == 1 && n.app.done2 == 1 && n.app.op1.isOk() && n.app.op2.isOk()
                  && n.app.op1.address() == kPeer && n.app.op2.address() == kPeer,
              "one rep completes both");
        check(n.listener.reps == 1, "one rep, one listener call");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.resolve(n.app.op2, "OTHER002");
        n.tick(1);
        check(n.slotOp(arp::Op::Req, makeName("OTHER001")), "first name req");
        check(pump(n, nullptr), "first out");
        n.tick(2);
        check(n.slotOp(arp::Op::Req, makeName("OTHER002")), "second name req");
        check(pump(n, nullptr), "second out");
        n.tick(3);
        check(n.wire.transmitted() == 2u, "two names: two reqs");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER002")), "rep 2");
        n.tick(4);
        check(n.app.done1 == 0 && n.app.done2 == 1 && n.app.op2.isOk(), "rep completes its name only");
        check(inject(n, base::Route{base::addr_t::kBroadcast, base::addr_t{0x22}}, arp::Op::Rep,
                     makeName("OTHER001")),
              "rep 1");
        n.tick(5);
        check(n.app.done1 == 1 && n.app.op1.address() == base::addr_t{0x22}, "address from route.src");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "early rep");
        n.tick(1);
        check(n.app.done1 == 1 && n.app.op1.isOk(), "rep before req write completes search");
        check(n.wire.transmitted() == 0u, "completed search writes no req");
    }
}

void testSharedSource()
{
    Node n;
    n.ready();
    n.resolve(n.app.op1, "ABCDEFGH");
    n.arp.announce();
    n.wire.refuseNext();
    n.tick(1);
    check(n.wire.transmitted() == 0 && n.app.done1 == 0, "driver refusal keeps work pending");
    n.tick(2);
    check(n.slotOp(arp::Op::Req, n.app.op1.name), "request gets next turn");
    check(pump(n, nullptr), "request sent");
    n.tick(3);
    check(n.slotOp(arp::Op::Rep, n.name), "refused reply retried");
    check(pump(n, nullptr), "reply sent");
    n.arp.cancel(n.app.op1);
    n.tick(4);
    check(n.wire.idle() && n.app.done1 == 1, "no duplicate after retry");
}

void testReply()
{
    Node n;
    n.ready();
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "req 1");
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "req 2");
    check(inject(n, kFromPeer, arp::Op::Req, makeName("ABCDEFGH")), "foreign req");
    n.tick(1);
    n.tick(1);
    check(n.slotOp(arp::Op::Rep, n.name), "rep for own name");
    check(pump(n, nullptr), "rep out");
    n.tick(2);
    n.tick(3);
    check(n.wire.transmitted() == 1u && n.wire.slotChannel(0) == nullptr, "two reqs before write: one rep");

    check(inject(n, kFromPeer, arp::Op::Req, n.name), "req for active");
    n.tick(4);
    check(n.wire.transmitted() == 2u, "rep active");
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "req during active rep");
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "another req during active rep");
    n.tick(5);
    check(n.wire.transmitted() == 2u, "nothing new while slot busy");
    check(pump(n, nullptr), "active rep done");
    n.tick(6);
    check(n.wire.transmitted() == 3u && n.slotOp(arp::Op::Rep, n.name), "one rep after the active one");
    check(pump(n, nullptr), "follow-up out");
    n.tick(7);
    n.tick(8);
    check(n.wire.transmitted() == 3u, "no more reps");

    n.arp.announce();
    n.tick(9);
    check(n.wire.transmitted() == 4u && n.slotOp(arp::Op::Rep, n.name), "announce writes rep");
    check(pump(n, nullptr), "announce out");
    n.tick(10);
    check(n.listener.reps == 0, "own reps are not received");
}

void testNoName()
{
    Node n("");
    n.ready();
    check(inject(n, kFromPeer, arp::Op::Req, n.name), "req for empty name");
    n.arp.announce();
    n.tick(1);
    n.tick(2);
    check(n.wire.transmitted() == 0u, "node without name never answers");
    check(inject(n, kFromPeer, arp::Op::Rep, n.name), "rep with empty name");
    n.tick(3);
    check(n.listener.reps == 0, "empty name rep dropped");
}

void testListener()
{
    Node n;
    n.ready();
    check(inject(n, base::Route{base::addr_t::kBroadcast, base::addr_t{0x33}}, arp::Op::Rep, makeName("ABCDEFGH")),
          "unsolicited rep");
    n.tick(1);
    check(n.listener.reps == 1 && n.listener.addr == base::addr_t{0x33}
              && sameName(n.listener.name, makeName("ABCDEFGH")),
          "unsolicited rep to listener");

    n.resolve(n.app.op1, "OTHER001");
    n.tick(2);
    check(pump(n, nullptr), "req out");
    check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER002")), "other rep");
    n.tick(3);
    check(n.listener.reps == 2 && n.app.done1 == 0, "unmatched rep: listener only");
    n.tick(60);
    check(n.app.done1 == 1 && n.app.op1.status() == St::Timeout, "timeout");
    check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "late rep");
    n.tick(61);
    check(n.listener.reps == 3 && n.app.done1 == 1, "late rep: listener only");
}

void testBadFrames()
{
    Node n;
    n.ready();
    const Name full = makeName("ABCDEFGH");
    n.resolve(n.app.op1, "ABCDEFGH");
    n.tick(1);
    check(pump(n, nullptr), "req out");
    check(inject(n, kFromPeer, static_cast<arp::Op>(2), full), "bad op");
    check(inject(n, base::Route{kSelf, kPeer}, arp::Op::Rep, full), "unicast rep");
    n.tick(2);
    check(inject(n, base::Route{base::addr_t::kBroadcast, base::addr_t::kNone}, arp::Op::Rep, full),
          "rep from None");
    check(inject(n, kFromPeer, arp::Op::Rep, full, 4), "truncated rep");
    n.tick(3);
    check(inject(n, base::Route{kSelf, kPeer}, arp::Op::Req, n.name), "unicast req");
    check(inject(n, base::Route{base::addr_t{0x22}, kPeer}, arp::Op::Rep, full), "rep to another node");
    n.tick(4);
    check(inject(n, kFromPeer, static_cast<arp::Op>(255), n.name), "op 255");
    n.tick(5);
    check(n.listener.reps == 0 && n.app.done1 == 0, "bad frames ignored");
    check(n.wire.transmitted() == 1u, "bad frames: no rep");
    check(inject(n, kFromPeer, arp::Op::Rep, full), "good rep");
    n.tick(6);
    check(n.listener.reps == 1 && n.app.done1 == 1 && n.app.op1.isOk(), "search still alive");
}

void testDown()
{
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.tick(1);
        check(n.app.op1.status() == St::Active, "req written");
        n.resolve(n.app.op2, "OTHER002");
        check(inject(n, kFromPeer, arp::Op::Req, n.name), "own req");
        n.tick(2);
        check(n.wire.transmitted() == 1u, "req and rep wait for the slot");
        check(n.ctl.setAddress(base::addr_t::kNone), "clear address");
        n.tick(3);
        check(n.app.done1 == 1 && n.app.op1.error() == Resolve::Error::NoAddress, "down: active search failed");
        check(n.app.done2 == 1 && n.app.op2.error() == Resolve::Error::NoAddress, "down: queued search failed");
        check(n.ctl.setAddress(kSelf), "address back");
        check(pump(n, nullptr), "slot freed");
        n.tick(4);
        n.tick(5);
        check(n.wire.transmitted() == 1u, "down: unwritten req and rep dropped");
        check(inject(n, kFromPeer, arp::Op::Rep, makeName("OTHER001")), "rep after down");
        n.tick(6);
        check(n.app.done1 == 1 && n.listener.reps == 1, "failed search ignores rep");
    }
    {
        Node n;
        n.ready();
        n.resolve(n.app.op1, "OTHER001");
        n.tick(1);
        check(n.wire.close(), "close transport");
        n.tick(2);
        check(n.app.done1 == 1 && n.app.op1.error() == Resolve::Error::NoAddress, "link down fails search");
        n.resolve(n.app.op1, "OTHER001");
        n.tick(3);
        check(n.app.done1 == 2 && n.app.op1.error() == Resolve::Error::NoAddress, "resolve while link down");
        n.wire.open();
        n.tick(4);
        n.resolve(n.app.op1, "OTHER001");
        n.tick(5);
        check(n.slotOp(arp::Op::Req, makeName("OTHER001")), "resolve after up");
    }
}

} // namespace

int main()
{
    testFrameImages();
    testResolveOk();
    testTimeoutFromWrite();
    testRefusals();
    testManySearches();
    testSharedSource();
    testReply();
    testNoName();
    testListener();
    testBadFrames();
    testDown();
    std::cout << "sizeof host Arp=" << sizeof(ArpT) << " Resolve=" << sizeof(Resolve) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK arp\n";
    return 0;
}
