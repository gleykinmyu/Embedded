/**
 * Прототип терминирующего слоя и двойной вложенности (ARCHITECTURE.md, T2).
 *
 * Узел: MockTransport → Pass (сквозной, ключ PassKey) → Msg (терминирующий, ключ 0..3) → App.
 * Кадр App: [Pass 16 бит][Msg 8 бит][Value 8 бит]. Два узла, кадры перекачивает тест.
 */

#include <cstdint>
#include <cstring>
#include <iostream>

#include "comm/comm.hpp"
#include "mock_transport.hpp"
#include "toy/msg.hpp"
#include "toy/pass.hpp"

namespace {

int g_fail = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL " << what << '\n';
        ++g_fail;
    }
}

using comm::Job;
using comm::Priority;
using comm::TxChannel;

using comm::TxResult;
using toy::MsgMeta;
using toy::Send;
using St = Job::Status;

using Wire = comm::MockTransport<1>;
using PassT = toy::Pass<Wire>;
using MsgT = toy::Msg<PassT>;

static_assert(comm::IsService<PassT>::value, "Pass is a service");
static_assert(comm::IsService<MsgT>::value, "Msg is a service");
static_assert(MsgT::kPayloadBits == Wire::kPayloadBits - 24u, "budget subtracts both headers");

constexpr MISC::time_t kAckMs = 10;

struct Value {
    uint8_t v = 0;
    int* visits = nullptr;

    template <typename S>
    void serialize(S& s)
    {
        if (visits) ++*visits;
        bitsery::custom::putBits<8>(s, v);
    }
};

/** Прикладной протокол над Msg: две операции и канал датаграмм. */
struct App : comm::Proto<MsgT, 0>, toy::ISendSource, comm::IJobOwner {
    explicit App(MsgT& msg)
        : comm::Proto<MsgT, 0>(msg)
    {
        for (Send* op : {&op1, &op2}) {
            op->owner = this;
            op->source = this;
            op->retries = 2;
        }
    }


    Send op1;
    Send op2;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    bool decline1 = false;
    int writes1 = 0;
    int writes2 = 0;
    int done1 = 0;
    int done2 = 0;
    St st1 = St::Idle;
    St st2 = St::Idle;

    uint8_t beaconValue = 0;
    int beaconDones = 0;
    TxResult beaconLast = TxResult::NotSent;

    int rx = 0;
    uint8_t rxValue = 0;
    MsgMeta rxMeta{};

    void send1(toy::addr_t peer, uint8_t value)
    {
        op1.peer = peer;
        data1 = value;
        _lower.submit(kId, op1);
    }

    void send2(toy::addr_t peer, uint8_t value)
    {
        op2.peer = peer;
        data2 = value;
        _lower.submit(kId, op2);
    }

    void onWrite(Send& op) override
    {
        if (&op == &op1) {
            ++writes1;
            if (decline1) {
                return;
            }
            _lower.sendAttempt(op, Value{data1});
        } else {
            ++writes2;
            _lower.sendAttempt(op, Value{data2});
        }
    }

    void onDone(Job& job) noexcept override
    {
        if (&job == &op1) {
            ++done1;
            st1 = job.status();
        } else {
            ++done2;
            st2 = job.status();
        }
    }

    void onReceive(const MsgMeta& meta, comm::Reader& reader, MISC::time_t) override
    {
        Value value{};
        reader.object(value);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        ++rx;
        rxValue = value.v;
        rxMeta = meta;
    }

    void requestBeacon() { require(Priority::Low); }
    int visits = 0;
    void onWrite(MISC::time_t) override
    {
        check(send({0, true, false}, Value{beaconValue, &visits}, 0x1234), "beacon accepted");
    }

    void onDone(uintptr_t id, TxResult result) override
    {
        check(id == 0x1234, "token crosses both layers");
        ++beaconDones;
        beaconLast = result;
    }
};

struct Node {
    explicit Node(toy::addr_t addr)
        : pass(wire, addr)
        , msg(pass, kAckMs)
        , app(msg)
    {}

    ~Node() { (void)wire.close(); }

    void tick(MISC::time_t now)
    {
        wire.tick(now);
        msg.tick(now);
    }

    Wire wire;
    PassT pass;
    MsgT msg;
    App app;
};

/** Кадр в слоте @a from: true — был. Отдаёт его @a to (или теряет) и завершает слот. */
bool pump(Node& from, Node* to)
{
    if (from.wire.slotChannel(0) == nullptr) {
        return false;
    }
    if (to != nullptr) {
        check(to->wire.inject(from.wire.data(0), from.wire.size(0)), "inject");
    }
    check(from.wire.complete(0, true), "complete slot");
    return true;
}

bool slotIs(const Node& n, std::initializer_list<uint8_t> bytes)
{
    if (n.wire.size(0) != bytes.size()) {
        return false;
    }
    return std::memcmp(n.wire.data(0), bytes.begin(), bytes.size()) == 0;
}

void up(Node& a, Node& b, MISC::time_t now)
{
    a.tick(now);
    b.tick(now);
}

void testAckedOnce()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.send1(2, 0x5A);
    check(a.app.op1.isBusy() && a.app.done1 == 0, "submit returns nothing, op busy");
    a.tick(1);
    check(slotIs(a, {0x12, 0x10, 0x40, 0x5A}), "data frame: three headers");
    check(pump(a, &b), "data out");
    b.tick(2);
    check(b.app.rx == 1 && b.app.rxValue == 0x5A && b.app.rxMeta.peer == 1 && b.app.rxMeta.reliable,
          "parsed back through two layers");
    check(slotIs(b, {0x11, 0x20, 0x80}), "ack frame");
    check(pump(b, &a), "ack out");
    a.tick(3);
    check(a.app.done1 == 1 && a.app.st1 == St::Ok && a.app.op1.attempts() == 1, "op ok once");
    a.tick(30);
    a.tick(60);
    check(a.app.done1 == 1 && a.app.writes1 == 1, "no late result, no retry");
    b.tick(61);
}

void testRetryRewrites()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.send1(2, 0x01);
    a.tick(1);
    check(pump(a, nullptr), "first attempt lost");
    a.app.data1 = 0x02;
    a.tick(5);
    check(a.app.writes1 == 1, "no retry before timeout");
    a.tick(12);
    check(a.app.writes1 == 1, "retry requested by msg tick, served by next transport tick");
    a.tick(13);
    check(a.app.writes1 == 2 && slotIs(a, {0x12, 0x10, 0x40, 0x02}), "retry rewritten from source data");
    check(pump(a, &b), "second attempt");
    b.tick(14);
    check(pump(b, &a), "ack");
    a.tick(15);
    check(a.app.done1 == 1 && a.app.st1 == St::Ok && a.app.op1.attempts() == 2, "ok after retry");
    check(b.app.rx == 1 && b.app.rxValue == 0x02, "peer got the rewritten value");
}

void testDuplicateAcked()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.send1(2, 0x07);
    a.tick(1);
    check(pump(a, &b), "data");
    b.tick(2);
    check(pump(b, nullptr), "ack lost");
    a.tick(12);
    a.tick(13);
    check(a.app.writes1 == 2 && pump(a, &b), "retry after lost ack");
    b.tick(14);
    check(b.app.rx == 1, "duplicate not delivered twice");
    check(pump(b, &a), "ack again");
    a.tick(15);
    check(a.app.done1 == 1 && a.app.st1 == St::Ok, "ok after duplicate");
}

void testTimeout()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.op1.retries = 1;
    a.app.send1(2, 0x09);
    MISC::time_t now = 1;
    for (int i = 0; i < 6; ++i, now += 11) {
        a.tick(now);
        (void)pump(a, nullptr);
    }
    check(a.app.writes1 == 2, "attempts = 1 + retries");
    check(a.app.done1 == 1 && a.app.st1 == St::Timeout, "timeout once");
}

void testDeclineKeepsSlot()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.decline1 = true;
    a.app.send1(2, 0x11);
    a.app.send2(2, 0x22);
    a.tick(1);
    check(a.app.writes1 == 1 && a.app.writes2 == 1, "both sources asked in one write");
    check(slotIs(a, {0x12, 0x10, 0x41, 0x22}), "declined op gave its slot to the next");
    check(a.wire.transmitted() == 1u, "one frame");
    a.tick(2);
    check(a.app.done1 == 1 && a.app.st1 == St::Failed && a.app.op1.error() == Send::Error::NoData,
          "declined op failed with NoData");
    check(pump(a, &b), "data");
    b.tick(3);
    check(pump(b, &a), "ack");
    a.tick(4);
    check(a.app.done2 == 1 && a.app.st2 == St::Ok, "next op ok");
}

void testStopAndWait()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.send1(2, 0x31);
    a.app.send2(2, 0x32);
    a.tick(1);
    check(pump(a, &b), "first data");
    a.tick(2);
    check(a.wire.slotChannel(0) == nullptr && a.app.writes2 == 0, "second waits for ack");
    b.tick(3);
    check(pump(b, &a), "ack");
    a.tick(4);
    check(a.app.done1 == 1 && a.app.writes2 == 1 && slotIs(a, {0x12, 0x10, 0x41, 0x32}),
          "second goes in the tick of the ack");
    check(pump(a, &b), "second data");
    b.tick(5);
    check(pump(b, &a), "second ack");
    a.tick(6);
    check(a.app.done2 == 1 && a.app.st2 == St::Ok, "second ok");
}

void testDatagramThrough()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.beaconValue = 0x33;
    a.app.requestBeacon();
    a.tick(1);
    check(a.app.visits == 1, "one serialization through two headers");
    check(slotIs(a, {0x1F, 0x10, 0x00, 0x33}), "datagram frame broadcast");
    check(pump(a, &b), "datagram out");
    a.tick(2);
    check(a.app.beaconDones == 1 && a.app.beaconLast == TxResult::Sent, "channel done from transport");
    b.tick(2);
    check(b.app.rx == 1 && b.app.rxValue == 0x33 && !b.app.rxMeta.reliable && b.app.rxMeta.broadcast,
          "datagram delivered");
    check(b.wire.slotChannel(0) == nullptr, "datagram not acked");
}

void testLinkDown()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    check(a.wire.close(), "close");
    a.tick(1);
    a.app.send1(2, 0x44);
    check(a.app.done1 == 0, "no result inside submit");
    a.tick(2);
    check(a.app.done1 == 1 && a.app.st1 == St::Failed && a.app.op1.error() == Send::Error::LinkDown,
          "link down result on tick");
    a.wire.open();
    a.tick(3);
    a.app.send1(2, 0x45);
    a.tick(4);
    check(a.wire.slotChannel(0) != nullptr, "attempt in flight");
    check(a.wire.close(), "close with attempt");
    a.tick(5);
    a.tick(6);
    check(a.app.done1 == 2 && a.app.st1 == St::Aborted, "link down aborts active op");
}

void testCancelOp()
{
    Node a(1);
    Node b(2);
    up(a, b, 0);
    a.app.send1(2, 0x50);
    a.msg.cancel(a.app.op1);
    a.tick(1);
    check(a.app.done1 == 1 && a.app.st1 == St::Aborted && a.app.writes1 == 0, "cancelled before write");
}

} // namespace

int main()
{
    testAckedOnce();
    testRetryRewrites();
    testDuplicateAcked();
    testTimeout();
    testDeclineKeepsSlot();
    testStopAndWait();
    testDatagramThrough();
    testLinkDown();
    testCancelOp();
    std::cout << "sizeof host Pass=" << sizeof(PassT) << " Msg=" << sizeof(MsgT) << " Send=" << sizeof(Send) << '\n';
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK layers\n";
    return 0;
}
