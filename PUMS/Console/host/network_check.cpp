#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "mock_transport.hpp"
#include "smcp/new_smcp/node.hpp"

using namespace smcp::proto;
using Wire = comm::MockTransport<3>;
using Stack = Node<Wire, 2, 6>;
using Message = Stack::Message;
using Send = Message::Send;
using Error = msg::Error;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::abort(); } } while (0)

struct Byte {
    static constexpr uint8_t kId = 3;
    uint8_t value{};
    template<class S> void serialize(S& s) { s.value1b(value); }
};

struct App : comm::Proto<Message, Byte::kId> {
    using Endpoint = comm::Proto<Message, Byte::kId>;
    explicit App(Message& lower) : Endpoint(lower) {}
    msg::Meta target{}, source{};
    int done = 0, calls = 0;
    Byte last{};
    void datagram(msg::Meta to) {
        target = to;
        require(comm::Priority::Mid);
    }
    void onWrite(MISC::time_t) override { CHECK(send(target, Byte{42}, 123)); }
    void onDone(uintptr_t id, comm::TxResult result) override {
        CHECK(id == 123 && result == comm::TxResult::Sent);
        ++done;
    }
    void onReceive(const msg::Meta& meta, comm::Reader& reader, MISC::time_t) override {
        reader.object(last);
        source = meta;
        ++calls;
    }
};

static uint8_t input[msg::seg::kMessageSizeMax], output[sizeof input];

struct Station : arp::IArpListener, hb::IHbListener, fault::Listener, msg::Receiver {
    Wire wire;
    Name name{"node"};
    Stack node{wire, name, *this, *this, 100, this, this};
    App app{node.message};
    uint8_t small[8][128]{};
    uint32_t capacity = sizeof output;
    unsigned blocks = 0, faults = 0, ups = 0, downs = 0;
    Error error{};
    explicit Station(uint8_t addr) { CHECK(node.ncp.assign(addr)); }
    ~Station() {
        node.stop();
        CHECK(wire.close());
        node.tick(0);
        CHECK(wire.idle());
    }
    void onRep(const Name&, base::addr_t) override {}
    void onConnected(base::addr_t, hb::Role) override { ++ups; }
    void onDisconnected(base::addr_t, hb::Reason) override { ++downs; }
    bool onAccept(base::addr_t) override { return true; }
    void onFault(base::addr_t, uint8_t detail, const Name& n) override {
        CHECK(detail == 17 && n.text[0] == 'n');
        ++faults;
    }
    msg::Buffer acquire(msg::Meta key, uint32_t n) override {
        return {n <= 128 ? small[key.txn % 8] : output, capacity};
    }
    void received(msg::Meta, msg::Buffer, uint32_t, Error e) override {
        error = e;
        if (e == Error{}) ++blocks;
    }
};

enum class Mode { Normal, Drop, Duplicate, Corrupt, Failed, Hold };
void move(Station& a, Station& b, Mode mode = Mode::Normal)
{
    if (mode == Mode::Hold) return;
    for (int i = 2; i >= 0; --i) {
        if (!a.wire.slotChannel(i)) continue;
        auto len = a.wire.size(i);
        uint8_t raw[Wire::kCap]{};
        std::memcpy(raw, a.wire.data(i), len);
        if (mode == Mode::Corrupt) raw[7] ^= 0x40;
        if (mode != Mode::Drop && mode != Mode::Failed) CHECK(b.wire.inject(raw, len));
        if (mode == Mode::Duplicate) CHECK(b.wire.inject(raw, len));
        CHECK(a.wire.complete(i, mode != Mode::Failed));
    }
}

struct Link {
    Station a{1}, b{2};
    MISC::time_t now = 0;
    Link() { run(55); CHECK(a.node.base.isReady() && b.node.base.isReady()); }
    void step(Mode out = Mode::Normal, Mode back = Mode::Normal) {
        a.node.tick(now);
        b.node.tick(now++);
        move(a, b, out);
        move(b, a, back);
    }
    void run(unsigned ticks) { while (ticks--) step(); }
};

void address()
{
    Station a(1), b(1);
    for (unsigned i = 0; i < 60; ++i) {
        a.node.tick(i);
        b.node.tick(i);
        move(a,b);
        move(b,a);
    }
    CHECK(a.node.ncp.conflict() && b.node.ncp.conflict());
    CHECK(!a.node.ncp.assign(1));
    CHECK(a.node.ncp.assign(2));
    for (unsigned i = 60; i < 120; ++i) {
        a.node.tick(i);
        b.node.tick(i);
        move(a,b);
        move(b,a);
    }
    CHECK(a.node.base.isReady());
    CHECK(b.node.ncp.assign(2));
    for (unsigned i = 120; i < 180; ++i) {
        a.node.tick(i);
        b.node.tick(i);
        move(a,b);
        move(b,a);
    }
    CHECK(a.node.base.isReady() && b.node.ncp.conflict());
    CHECK(a.node.fault.report(17));
    CHECK(!a.node.fault.report(18));
    a.node.tick(180);
    move(a,a);
    a.node.tick(181);
    CHECK(a.node.ncp.conflict() && !a.node.base.isReady());
}

void shortJobs()
{
    Send x,y,z;
    Link l;
    auto& a = l.a.node.message;
    auto& b = l.b.node.message;
    l.a.app.datagram({2});
    l.run(3);
    CHECK(l.a.app.done == 1 && l.b.app.last.value == 42 && !l.b.app.source.broadcast);
    l.a.app.datagram({{},0,true});
    CHECK(l.a.node.fault.report(17));
    l.run(3);
    CHECK(l.b.faults == 1 && l.b.app.source.broadcast && l.a.app.done == 2);
    auto one = a.open(2), two = a.open(2), other = b.open(1);
    CHECK(one == 1 && two == 2 && other == 32);
    Byte first{11}, second{12}, third{13};
    CHECK(a.sendShort<3>(x,{2,one},first));
    CHECK(a.sendShort<3>(y,{2,two},second));
    CHECK(b.sendShort<3>(z,{1,other},third));
    l.step();
    l.step(Mode::Normal, Mode::Drop);
    CHECK(!x.isOk() && !y.isOk());
    l.run(48);
    CHECK(x.isOk() && y.isOk() && z.isOk());
    CHECK(l.b.app.calls == 4 && l.a.app.calls == 1);
    CHECK(!a.sendShort<3>(x,{2,one},first));
    CHECK(b.sendShort<3>(z,{1,one},third));
    l.step(Mode::Normal,Mode::Failed);
    l.run(6);
    CHECK(z.isOk() && l.a.app.calls == 2 && l.a.app.source.txn == one);
    CHECK(a.close(2,one));
    CHECK(!a.sendShort<3>(x,{2,one},first));
    CHECK(a.cancel(2,two));
    l.run(205);
    CHECK(a.open(2) != 0);
}

void block(uint32_t size, bool broadcast = false)
{
    Send job;
    Link l;
    auto& m = l.a.node.message;
    const auto peer = broadcast ? base::addr_t::kBroadcast : base::addr_t{2};
    const msg::txn_t id = broadcast ? 0 : m.open(2);
    CHECK(!m.sendBlock(job,{peer,id},input,sizeof(input)+1));
    CHECK(m.sendBlock(job,{peer,id},input,size));
    if (broadcast) {
        Send second;
        CHECK(!m.sendBlock(second,{peer,0},input,size));
    }
    if (size == sizeof input) l.a.node.heart.connect(2);
    for (unsigned i=0; i < size+100 && job.isBusy(); ++i) l.step();
    CHECK(job.isOk() && l.b.blocks == 1);
    CHECK(!std::memcmp(input,size <= 128 ? l.b.small[id%8] : output,size));
    if (broadcast) CHECK(l.b.wire.transmitted() == 1);
    if (size == sizeof input) CHECK(l.a.ups == 1 && l.b.ups == 1 && !l.a.downs && !l.b.downs);
}

void recovery()
{
    Send x,y;
    Link l;
    auto& m = l.a.node.message;
    auto a = m.open(2), b = m.open(2);
    CHECK(m.sendBlock(x,{2,a},input,52));
    CHECK(m.sendBlock(y,{2,b},input+1,60));
    l.a.wire.refuseNext();
    l.step();
    l.step(Mode::Normal,Mode::Drop);
    l.run(2);
    l.step(Mode::Drop);
    l.step(Mode::Duplicate);
    l.run(150);
    CHECK(x.isOk() && y.isOk() && l.b.blocks == 2);
    CHECK(!std::memcmp(l.b.small[a],input,52));
    CHECK(!std::memcmp(l.b.small[b],input+1,60));
    auto c = m.open(2);
    l.b.node.message.setWindow(0);
    CHECK(m.sendBlock(x,{2,c},input,7));
    l.run(60);
    CHECK(x.isBusy() && l.b.blocks == 2);
    l.b.node.message.setWindow(65535);
    l.run(20);
    CHECK(x.isOk() && l.b.blocks == 3);
    auto d = m.open(2);
    CHECK(m.sendBlock(x,{2,d},input,7));
    l.run(2);
    l.step(Mode::Corrupt);
    l.run(12);
    CHECK(x.error == Error::Crc && l.b.error == Error::Crc);
    l.b.capacity = 1;
    auto e = m.open(2);
    CHECK(m.sendBlock(y,{2,e},input,8));
    l.run(5);
    CHECK(y.error == Error::Overflow && l.b.error == Error::Overflow);
}

void failures()
{
    Send x;
    Link l;
    auto& m = l.a.node.message;
    auto a = m.open(2);
    Byte value{1};
    CHECK(m.sendShort<3>(x,{2,a},value));
    for (unsigned i=0; i<180; ++i) l.step(Mode::Drop);
    CHECK(x.status() == comm::Job::Status::Timeout);
    auto b = m.open(2);
    CHECK(m.sendBlock(x,{2,b},input,64));
    l.step(Mode::Hold);
    CHECK(m.cancel(2,b));
    l.step();
    CHECK(x.status() == comm::Job::Status::Aborted);
    auto c = m.open(2);
    CHECK(m.sendBlock(x,{2,c},input,64));
    l.step(Mode::Hold);
    CHECK(l.a.wire.close());
    l.a.node.tick(l.now++);
    CHECK(x.status() == comm::Job::Status::Aborted);
    CHECK(!m.open(2));
}

template<class Body>
void injectSegment(Station& to, msg::txn_t txn, uint16_t number, const Body& body)
{
    const msg::Header header{txn,msg::Type::CtrlMsg,static_cast<uint8_t>(msg::CtrlId::Seg)};
    base::Header baseHeader{};
    baseHeader.proto = base::Proto::Message;
    baseHeader.route = {2,1};
    const comm::Frame segment{msg::seg::Header{number},body};
    const comm::Frame message{header,segment};
    const comm::Frame packet{baseHeader,message};
    uint8_t bytes[16]{};
    bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{bytes,sizeof bytes}};
    writer.object(packet);
    CHECK(to.wire.inject(bytes,writer.adapter().writtenBytesCount()));
}

void malformed()
{
    Link l;
    auto& a = l.a.node.message;
    Send x;
    auto id = a.open(2);
    CHECK(a.sendBlock(x,{2,id},input,20));
    injectSegment(l.b,id,1,msg::seg::Data{}); // no Begin
    l.run(4);
    CHECK(x.error == Error::Protocol);
    id = a.open(2);
    CHECK(a.sendBlock(x,{2,id},input,20));
    l.run(2);
    injectSegment(l.b,id,msg::seg::Header::kEnd,msg::seg::End{});
    l.run(4);
    CHECK(x.error == Error::Protocol && l.b.error == Error::Protocol);
    id = a.open(2);
    CHECK(a.sendBlock(x,{2,id},input,20));
    l.run(2);
    injectSegment(l.b,id,5,msg::seg::Data{});
    l.run(4);
    CHECK(x.error == Error::Protocol);
}

void loss()
{
    for (unsigned lost : {0u,1u,2u,3u,4u,5u,6u,7u,8u}) {
        Send x;
        Link l;
        auto& m = l.a.node.message;
        auto id = m.open(2);
        CHECK(m.sendBlock(x,{2,id},input,18));
        for (unsigned i=0; i<160; ++i)
            l.step(i == lost ? Mode::Drop : Mode::Normal, i == lost ? Mode::Drop : Mode::Normal);
        CHECK(x.isOk() && l.b.blocks == 1 && !std::memcmp(input,l.b.small[id],18));
    }
    Send x;
    Link l;
    auto& m = l.a.node.message;
    auto id = m.open(2);
    CHECK(m.sendBlock(x,{2,id},input,18));
    l.run(2);
    l.step(Mode::Hold);
    auto& wire = l.a.wire;
    uint8_t saved[16]{};
    const auto len = wire.size(0);
    std::memcpy(saved,wire.data(0),len);
    CHECK(wire.complete(0,true));
    l.step(); // Data 2 before Data 1
    CHECK(l.b.wire.inject(saved,len));
    l.run(100);
    CHECK(x.isOk() && l.b.blocks == 1 && !std::memcmp(input,l.b.small[id],18));
    auto next = m.open(2);
    CHECK(m.sendBlock(x,{2,next},input,18));
    l.b.node.message.setWindow(0);
    l.run(180);
    CHECK(x.status() == comm::Job::Status::Timeout);
}

void pools()
{
    Link l;
    auto& m = l.a.node.message;
    for (unsigned i=0; i<6; ++i) CHECK(m.open(2));
    CHECK(!m.open(2));
    l.run(710);
    CHECK(m.open(2));

    Wire wire;
    Stack::Base baseLayer(wire);
    Stack::Base::Control control(baseLayer);
    msg::MessageProtocol<Stack::Base,64> many(baseLayer);
    CHECK(control.setAddress(10));
    wire.tick(0);
    baseLayer.tick(0);
    for (int i=0;i<31;++i) CHECK(many.open(11) == i+1);
    CHECK(!many.open(11));
    for (int i=0;i<32;++i) CHECK(many.open(9) >= 32);
    CHECK(!many.open(9));
    CHECK(many.open(12));
    CHECK(!many.open(13));
    many.stop();
    CHECK(wire.close());
}

struct Owner : comm::IJobOwner {
    unsigned calls = 0;
    void onDone(comm::Job& job) noexcept override {
        CHECK(!job.isBusy());
        ++calls;
    }
};

void dialog()
{
    Send s;
    Owner owner;
    s.owner = &owner;
    Link l;
    Byte command{8};
    auto& m = l.a.node.message;
    auto txn = m.open(2);
    CHECK(m.sendShort<3>(s,{2,txn},command));
    CHECK(!m.sendShort<3>(s,{2,txn},command));
    l.step(Mode::Duplicate);
    CHECK(!owner.calls);
    l.run(3);
    CHECK(owner.calls == 1 && s.isOk() && l.b.app.calls == 1);
    CHECK(m.sendBlock(s,{2,txn},input,7));
    l.run(230);
    CHECK(s.isOk() && owner.calls == 2 && l.b.blocks == 1);
    txn = m.open(2);
    CHECK(m.sendBlock(s,{2,txn},input,40));
    l.run(3);
    CHECK(l.a.node.ncp.assign(5));
    l.run(60);
    CHECK(owner.calls == 3 && s.status() == comm::Job::Status::Aborted);
    CHECK(l.a.node.base.isReady() && l.a.node.base.address() == base::addr_t{5});
}

void busy()
{
    Send s;
    Link l;
    for (unsigned i=0; i<6; ++i) CHECK(l.b.node.message.open(3));
    auto& m = l.a.node.message;
    Byte command{8};
    CHECK(m.sendShort<3>(s,{2,m.open(2)},command));
    l.run(5);
    CHECK(s.error == Error::Busy && !l.b.app.calls);
}

void recipients()
{
    Send first, second;
    Station a(1), b(2), c(3);
    auto step = [&](unsigned now) {
        a.node.tick(now);
        b.node.tick(now);
        c.node.tick(now);
        // Both peers see the same bus. Deliver the sender's slots in reverse order.
        for (int i=2;i>=0;--i) {
            if (!a.wire.slotChannel(i)) continue;
            CHECK(c.wire.inject(a.wire.data(i),a.wire.size(i)));
        }
        move(a,b);
        move(b,a);
        move(c,a);
    };
    for (unsigned i=0;i<55;++i) step(i);
    Byte left{18}, right{43};
    auto& m = a.node.message;
    CHECK(m.sendShort<3>(first,{2,m.open(2)},left));
    CHECK(m.sendShort<3>(second,{3,m.open(3)},right));
    for (unsigned i=55;i<62;++i) step(i);
    CHECK(first.isOk() && second.isOk());
    CHECK(b.app.calls == 1 && c.app.calls == 1);
    CHECK(b.app.last.value == 18 && c.app.last.value == 43);
}

void lateCompletion()
{
    Send oldJob, next;
    Link l;
    auto& m = l.a.node.message;
    const auto id = m.open(2);
    CHECK(m.sendBlock(oldJob,{2,id},input,25));
    l.step(Mode::Hold);
    CHECK(m.cancel(2,id));
    for (unsigned i=0;i<205;++i) l.step(Mode::Hold);
    CHECK(!oldJob.isBusy() && oldJob.error == Error::Aborted);
    Byte command{5};
    CHECK(m.sendShort<3>(next,{2,m.open(2)},command));
    l.step(Mode::Hold);
    CHECK(l.a.wire.complete(0,false));
    l.a.node.tick(l.now++);
    CHECK(next.isBusy() && l.a.wire.slotChannel(0) == nullptr);
    move(l.a,l.b);
    l.run(5);
    CHECK(next.isOk());
}

void saturation()
{
    Send jobs[3];
    Link l;
    auto& m = l.a.node.message;
    for (auto& job : jobs) CHECK(m.sendBlock(job,{2,m.open(2)},input,30));
    l.step(Mode::Hold);
    CHECK(l.a.wire.txSpace() == 0);
    l.a.node.heart.connect(2);
    const auto sent = l.a.wire.transmitted();
    for (unsigned i = 0; i < 10; ++i) l.step(Mode::Hold);
    CHECK(l.a.wire.transmitted() == sent);
    CHECK(l.a.wire.complete(1,false));
    l.step(Mode::Hold);
    CHECK(l.a.wire.transmitted() == sent + 1);
    comm::Reader reader{bitsery::custom::msb::InputAdapter<>{l.a.wire.data(1),l.a.wire.size(1)}};
    base::Header hdr{};
    reader.object(hdr);
    CHECK(hdr.proto == base::Proto::HeartBeat && hdr.prio == base::Priority::Max);
    move(l.a,l.b);
    l.run(100);
    CHECK(l.a.ups == 1 && l.b.ups == 1 && !l.a.downs && !l.b.downs);
    for (const auto& job : jobs) CHECK(job.isOk());
}

// Transport RX runs before HeartBeat::tick. Late RX must not revive a slot.
void heartbeatDeadline()
{
    constexpr uint8_t period = 25;
    constexpr MISC::time_t duration = period * hb::kMissLimit;
    for (MISC::time_t start : {MISC::time_t{100}, MISC::time_t{0xfffffff0u}}) {
        hb::Connection master;
        master.open(hb::Role::Master, base::addr_t{2}, 1, period);
        master.tick(start);
        master.onConnectAck(1, start + duration);
        CHECK(master.phase() == hb::Connection::Phase::Ended);
        CHECK(master.why() == hb::Reason::Lost);

        hb::Connection slave;
        slave.open(hb::Role::Slave, base::addr_t{1}, 1, period);
        slave.tick(start);
        slave.onPing(hb::Ping{hb::Conn{1}, 0}, start + duration - 1);
        CHECK(slave.phase() == hb::Connection::Phase::Up);
        slave.onPing(hb::Ping{hb::Conn{1}, 1}, start + 2 * duration - 1);
        CHECK(slave.phase() == hb::Connection::Phase::Ended);
        CHECK(slave.why() == hb::Reason::Lost);

        hb::Connection active;
        active.open(hb::Role::Master, base::addr_t{2}, 1, period);
        active.tick(start);
        active.onConnectAck(1, start);
        active.tick(start + period);
        active.accepted(hb::Op::Ping);
        active.onPong(hb::Ping{hb::Conn{1}, 0}, start + duration);
        CHECK(active.phase() == hb::Connection::Phase::Ended);
        CHECK(active.why() == hb::Reason::Lost);
    }
}

void occupiedRetry()
{
    Station owner(1);
    for (unsigned now = 0; now < 60; ++now) {
        owner.node.tick(now);
        for (int i = 0; i < 3; ++i)
            if (owner.wire.slotChannel(i)) CHECK(owner.wire.complete(i, true));
    }
    CHECK(owner.node.base.isReady());
    Station claimant(1);
    claimant.node.tick(60);
    move(claimant, owner);
    owner.node.tick(61);
    const auto sent = owner.wire.transmitted();
    move(owner, claimant, Mode::Failed);
    owner.node.tick(62);
    CHECK(owner.wire.transmitted() == sent + 1);
    move(owner, claimant);
    claimant.node.tick(63);
    CHECK(claimant.node.ncp.conflict());
}

int main()
{
    occupiedRetry();
    heartbeatDeadline();
    for (size_t i=0; i<sizeof input; ++i) input[i] = static_cast<uint8_t>(i*31+1);
    CHECK(MISC::Crc32::compute(nullptr,0) == 0);
    CHECK(MISC::Crc32::compute(reinterpret_cast<const uint8_t*>("123456789"),9) == 0xcbf43926);
    address();
    shortJobs();
    constexpr uint32_t sizes[] = {0, 1, 5, 6, 7, 24, msg::seg::kMessageSizeMax};
    for (auto size : sizes) block(size);
    block(41,true);
    recovery();
    failures();
    malformed();
    pools();
    loss();
    dialog();
    busy();
    recipients();
    lateCompletion();
    saturation();
    std::puts("OK network");
}
