/**
 * Хостовая проверка TxChannel, TxScheduler и Transport (ARCHITECTURE.md, R11, R12, R15, R21, R27).
 */

#include <cstdint>
#include <iostream>
#include <type_traits>

#include "bitsery/custom/extensions.hpp"
#include "comm/comm.hpp"
#include "mock_transport.hpp"

namespace {

int g_fail = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL " << what << '\n';
        ++g_fail;
    }
}

using comm::LinkEvent;
using comm::Priority;
using comm::TxChannel;
using comm::TxResult;

struct Pdu8 {
    uint8_t v = 0;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<8>(s, v);
    }
};

/** Единственный верхний транспорта. */
template <typename T>
struct Root : comm::Proto<T> {
    explicit Root(T& transport)
        : comm::Proto<T>(transport)
    {}

    using comm::Proto<T>::scheduler;
    bool push(TxChannel& ch, uintptr_t id, Pdu8 data) {
        return this->forward({&ch, id}, {}, data);
    }
    int rx = 0;
    uint8_t last = 0;
    MISC::time_t lastNow = 0;
    int ups = 0;
    int downs = 0;
    TxChannel* replyOnRx = nullptr;

    void onReceive(const comm::LinkMeta&, comm::Reader& reader, MISC::time_t now) override
    {
        Pdu8 pdu{};
        reader.object(pdu);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        ++rx;
        last = pdu.v;
        lastNow = now;
        if (replyOnRx != nullptr) {
            scheduler().require(*replyOnRx, Priority::Low);
        }
    }

    void onEvent(LinkEvent event) override
    {
        if (event == LinkEvent::Up) {
            ++ups;
        } else {
            ++downs;
        }
    }
};

/** Владелец одного канала. */
template <typename T>
struct Sender : TxChannel {
    Sender(Root<T>& r, uint8_t v, Priority prio = Priority::Low)
        : root(r)
        , value(v)
    {
        priority = prio;
    }

    Root<T>& root;
    TxChannel& ch = *this;
    uint8_t value;
    bool decline = false;
    bool keepSending = false;
    bool requestInWrite = false;
    bool sendTwice = false;
    bool tickInDone = false;
    T* transport = nullptr;
    Priority priority;
    uintptr_t lastId = 0;
    TxChannel* foreign = nullptr;
    int writes = 0;
    int dones = 0;
    TxResult last = TxResult::NotSent;

    void request() { root.scheduler().require(ch, priority); }


    void onWrite(MISC::time_t) override
    {
        ++writes;
        if (foreign) check(!root.push(*foreign, 0, {}), "foreign channel rejected");
        if (requestInWrite) {
            root.scheduler().require(ch, priority);
        }
        if (decline) {
            return;
        }
        root.push(ch, writes, Pdu8{value});
        if (sendTwice) {
            root.push(ch, 0, Pdu8{static_cast<uint8_t>(value + 1u)});
        }
    }

    void onDone(uintptr_t id, TxResult result) override
    {
        lastId = id;
        ++dones;
        last = result;
        if (keepSending) {
            root.scheduler().require(ch, priority);
        }
        if (tickInDone && transport != nullptr) {
            transport->tick(0);
        }
    }
};

using Port1 = comm::MockTransport<1>;
using Port2 = comm::MockTransport<2>;

static_assert(comm::IsService<Port1>::value, "mock transport is a service");
static_assert(!comm::IsService<int>::value, "int is not a service");
static_assert(std::is_same<Port1::Meta, comm::LinkMeta>::value, "transport meta");

void testCoalesce()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 0x11);
    s.request();
    s.request();
    s.request();
    check(s.ch.queued(), "queued after requests");
    t.tick(0);
    check(t.transmitted() == 1u && t.holds(s), "one frame for three requests");
    check(t.data(0)[0] == 0x11, "frame value");
    s.request();
    check(s.ch.queued(), "request while active marks repeat");
    t.tick(1);
    check(t.transmitted() == 1u && s.dones == 0, "no second frame while active");
    check(t.complete(0, true), "complete");
    s.request();
    t.tick(2);
    check(s.dones == 1 && s.last == TxResult::Sent, "done sent");
    check(t.transmitted() == 2u && t.holds(s), "repeat goes in same tick");
    check(t.complete(0, true), "complete repeat");
    t.tick(3);
    check(s.dones == 2 && !s.queued() && t.idle(), "idle after repeat");
}

void testDecline()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> a(root, 0xA1);
    Sender<Port1> b(root, 0xB2);
    a.decline = true;
    a.request();
    b.request();
    t.tick(0);
    check(a.writes == 1 && a.dones == 0 && !a.queued(), "declined channel idle without done");
    check(t.transmitted() == 0u && t.txSpace() == 1u, "decline keeps slot");
    check(b.ch.queued(), "decline spends tick budget");
    t.tick(1);
    check(t.transmitted() == 1u && t.data(0)[0] == 0xB2, "next channel served next tick");
    check(t.complete(0, true), "complete b");
    t.tick(2);
    check(b.dones == 1 && t.idle(), "decline drained");
}

void testRequestInWriteDeclined()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 1);
    s.decline = true;
    s.requestInWrite = true;
    s.request();
    t.tick(0);
    check(s.writes == 1 && s.ch.queued(), "self request in declined write requeues once");
    t.tick(1);
    check(s.writes == 2, "served again next tick");
    s.requestInWrite = false;
    t.tick(2);
    check(s.writes == 3 && !s.queued(), "settles when request stops");
}

void testPriority()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> low(root, 3, Priority::Low);
    Sender<Port1> max(root, 0, Priority::Max);
    Sender<Port1> mid(root, 2, Priority::Mid);
    low.request();
    max.request();
    mid.request();
    t.tick(0);
    check(t.data(0)[0] == 0, "max first");
    check(t.complete(0, true), "c1");
    t.tick(1);
    check(t.data(0)[0] == 2, "mid second");
    check(t.complete(0, true), "c2");
    t.tick(2);
    check(t.data(0)[0] == 3, "low last");
    check(t.complete(0, true), "c3");
    t.tick(3);
    check(t.idle(), "idle after priorities");
}

void testRoundRobin()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> a(root, 0xA0, Priority::Max);
    Sender<Port1> b(root, 0xB0, Priority::Max);
    Sender<Port1> low(root, 0x10, Priority::Low);
    a.keepSending = true;
    b.keepSending = true;
    a.request();
    b.request();
    low.request();
    uint8_t seen[4]{};
    for (int i = 0; i < 4; ++i) {
        t.tick(static_cast<MISC::time_t>(i));
        seen[i] = t.data(0)[0];
        check(t.complete(0, true), "rr complete");
    }
    check(seen[0] == 0xA0 && seen[1] == 0xB0 && seen[2] == 0xA0 && seen[3] == 0xB0, "round robin inside level");
    check(low.ch.queued(), "low starves behind busy max level");
    a.keepSending = false;
    b.keepSending = false;
    for (int i = 0; i < 4; ++i) {
        t.tick(static_cast<MISC::time_t>(10 + i));
        t.completeAll(true);
    }
    t.tick(20);
    check(low.dones == 1 && t.idle(), "low served once max level drains");
}

void testDoneOnlyFromTick()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 5);
    s.request();
    t.tick(0);
    check(t.complete(0, false), "complete failed");
    check(s.dones == 0 && t.holds(s), "no done before tick");
    t.tick(1);
    check(s.dones == 1 && s.last == TxResult::NotSent, "failed is not sent");
}

void testTransmitRefused()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 5);
    t.refuseNext();
    s.request();
    t.tick(0);
    check(t.transmitted() == 0u && s.dones == 0, "refusal has no callback");
    check(!s.queued() && t.idle(), "refused channel idle");
}

void testTimeout()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 5);
    t.setTimeout(5);
    s.request();
    t.tick(0);
    t.tick(4);
    check(s.dones == 0, "not yet timed out");
    t.tick(6);
    check(s.dones == 1 && s.last == TxResult::NotSent, "slot timeout is not sent");
}

void testTwoSlots()
{
    Port2 t;
    Root<Port2> root(t);
    Sender<Port2> a(root, 1);
    Sender<Port2> b(root, 2);
    Sender<Port2> c(root, 3);
    a.request();
    b.request();
    c.request();
    t.tick(0);
    check(t.transmitted() == 2u && c.ch.queued(), "two slots two frames");
    check(t.complete(t.slotOf(a.ch), true), "complete a");
    t.tick(1);
    check(a.dones == 1 && t.holds(c.ch), "freed slot reused in same tick");
    t.completeAll(true);
    t.tick(2);
    check(t.idle() && b.dones == 1 && c.dones == 1, "two slots drained");
}

void testLinkEvents()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 7);
    check(root.ups == 0, "no event before tick");
    t.tick(0);
    check(root.ups == 1 && root.downs == 0, "up on first tick");
    t.tick(1);
    check(root.ups == 1, "no repeated up");
    check(t.close(), "close");
    check(root.downs == 0, "down not delivered from close");
    t.tick(2);
    check(root.downs == 1, "down on next tick");
    s.request();
    t.tick(3);
    check(s.ch.queued() && t.transmitted() == 0u, "closed port keeps channel queued");
    t.open();
    t.tick(4);
    check(root.ups == 2 && t.transmitted() == 1u, "reopen reports up and sends in same tick");
    check(t.complete(0, true), "complete after reopen");
    t.tick(5);
}

void testAbortOnClose()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> a(root, 1);
    Sender<Port1> b(root, 2);
    a.request();
    b.request();
    t.tick(0);
    check(t.holds(a) && b.ch.queued(), "a active b queued");
    check(t.close(), "close");
    check(a.dones == 1 && a.last == TxResult::NotSent, "abort delivers not sent");
    check(b.ch.queued() && b.dones == 0, "queued survives close");
    check(t.close(), "second close ok");
}

void testRx()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> reply(root, 0x77);
    root.replyOnRx = &reply.ch;
    const uint8_t frame[] = {0x5A};
    check(t.inject(frame, sizeof frame), "inject");
    t.tick(77);
    check(root.rx == 1 && root.last == 0x5A && root.lastNow == 77, "rx with now");
    check(t.transmitted() == 1u && t.data(0)[0] == 0x77, "reply from rx goes in same tick");
    check(t.complete(0, true), "complete reply");
    t.tick(78);
    check(t.inject(frame, 0), "inject empty");
    t.tick(79);
    check(root.rx == 1, "short frame dropped by upper");
}

void testReentrantTick()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 1);
    s.transport = &t;
    s.tickInDone = true;
    s.request();
    t.tick(0);
    check(t.complete(0, true), "complete");
    t.tick(1);
    check(s.dones == 1, "tick inside done ignored");
}

void testCancel()
{
    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 1);
    s.request();
    s.cancel();
    check(!s.queued(), "cancel queued");
    t.tick(0);
    check(t.transmitted() == 0u && s.dones == 0, "cancelled channel not sent, no done");
    s.request();
    t.tick(1);
    s.request();
    s.cancel();
    check(t.holds(s) && !s.ch.queued(), "cancel active drops repeat only");
    check(t.complete(0, true), "complete");
    t.tick(2);
    check(s.dones == 1 && !s.queued() && t.transmitted() == 1u, "no repeat after cancel");
}

void testDestroyQueued()
{
    Port1 t;
    Root<Port1> root(t);
    {
        Sender<Port1> s(root, 1);
        s.request();
    }
    check(t.idle(), "destroyed queued channel leaves queue");
    t.tick(0);
    check(t.transmitted() == 0u, "nothing sent");
}

void testTokens()
{
    Port2 t;
    Root<Port2> root(t);
    Sender<Port2> low(root, 1), urgent(root, 2);
    low.foreign = &urgent;
    low.requestInWrite = true;
    low.request();
    t.tick(0);
    check(t.slotChannel(0) == &low && t.slotChannel(1) == &low, "two outstanding frames");
    urgent.request();
    urgent.priority = Priority::Max;
    urgent.request();
    t.tick(1);
    check(urgent.writes == 0, "no preemption");
    check(t.complete(1, true), "complete second");
    t.tick(2);
    check(low.lastId == 2 && t.slotChannel(1) == &urgent, "reverse order and promotion");
    low.cancel();
    check(t.close(), "close outstanding");
    check(low.dones == 2 && low.lastId == 1 && urgent.dones == 1 && t.idle(), "exactly once");
}

void testSendContract()
{

    Port1 t;
    Root<Port1> root(t);
    Sender<Port1> s(root, 0x40);
    s.sendTwice = true;
    s.request();
    t.tick(0);
    check(t.transmitted() == 1u && t.data(0)[0] == 0x40, "second send by one grant dropped");
    check(t.complete(0, true), "complete");
    t.tick(1);
    Sender<Port1> other(root, 0x50);
    root.push(s, 0, Pdu8{0x99});
    check(t.transmitted() == 1u, "send outside write dropped");

}

void testUnboundDone()
{
    struct Quiet : TxChannel {
        Root<Port1>& root;
        TxChannel& ch = *this;
        int writes = 0;
        explicit Quiet(Root<Port1>& r)
            : root(r)
        {
        }
        void onWrite(MISC::time_t) override
        {
            ++writes;
            root.push(ch, 0, Pdu8{0x33});
        }
    };
    Port1 t;
    Root<Port1> root(t);
    Quiet q(root);
    root.scheduler().require(q, Priority::High);
    t.tick(0);
    check(t.complete(0, true), "complete");
    t.tick(1);
    check(q.writes == 1 && !q.queued(), "channel without done callback");
}

} // namespace

int main()
{
    testCoalesce();
    testDecline();
    testRequestInWriteDeclined();
    testPriority();
    testRoundRobin();
    testDoneOnlyFromTick();
    testTransmitRefused();
    testTimeout();
    testTwoSlots();
    testLinkEvents();
    testAbortOnClose();
    testRx();
    testReentrantTick();
    testCancel();
    testDestroyQueued();
    testTokens();
    testSendContract();
    testUnboundDone();
    std::cout << "sizeof host TxChannel=" << sizeof(TxChannel) << " MockTransport<1>=" << sizeof(Port1) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK transport\n";
    return 0;
}
