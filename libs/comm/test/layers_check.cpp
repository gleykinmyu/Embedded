// Two nested test services, one serialization and the original physical token.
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

using comm::Priority;

using comm::TxResult;
using toy::MsgMeta;

using Wire = comm::MockTransport<1>;
using PassT = toy::Pass<Wire>;
using MsgT = toy::Msg<PassT>;

static_assert(comm::IsService<PassT>::value, "Pass is a service");
static_assert(comm::IsService<MsgT>::value, "Msg is a service");
static_assert(MsgT::kPayloadBits == Wire::kPayloadBits - 24u, "budget subtracts both headers");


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

struct App : comm::Proto<MsgT, 0> {
    explicit App(MsgT& msg) : comm::Proto<MsgT, 0>(msg) {}

    uint8_t beaconValue = 0;
    int beaconDones = 0;
    TxResult beaconLast = TxResult::NotSent;

    int rx = 0;
    uint8_t rxValue = 0;
    MsgMeta rxMeta{};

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
        check(send({0, true}, Value{beaconValue, &visits}, 0x1234), "beacon accepted");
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
        , msg(pass)
        , app(msg)
    {}

    ~Node() { (void)wire.close(); }

    void tick(MISC::time_t now)
    {
        wire.tick(now);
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
    check(b.app.rx == 1 && b.app.rxValue == 0x33 && b.app.rxMeta.broadcast,
          "datagram delivered");
    check(b.wire.slotChannel(0) == nullptr, "datagram not acked");
}

} // namespace

int main()
{
    testDatagramThrough();
    if (g_fail != 0) {
        std::cerr << g_fail << " failure(s)\n";
        return 1;
    }
    std::cout << "OK layers\n";
    return 0;
}
