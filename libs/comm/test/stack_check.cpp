/**
 * Хостовая проверка TxJob, Transport, Protocol и тестового стека.
 */

#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <type_traits>
#include <utility>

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

struct BitParams {
    uint8_t prio = 5;
};

struct UpParams {
    uint8_t tag = 0x13;
    uint8_t prio = 5;
};

struct BitPdu {
    uint8_t code = 0xA5;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<8>(s, code);
    }
};

struct BadPdu {
    uint8_t v = 4;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<2>(s, v);
    }
};

struct BigPdu {
    uint8_t data[20]{};
    template <typename S>
    void serialize(S& s)
    {
        s.container1b(data);
    }
};

struct BitBaseHdr {
    uint8_t prio = 0;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<3>(s, prio);
    }
};

struct BitUpHdr {
    uint8_t tag = 0;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<5>(s, tag);
    }
};

struct BitRx {
    uint8_t prio = 0;
};

template <typename Lower>
struct BitUpper;

template <typename Lower>
struct BitBase : comm::Protocol<Lower> {
    explicit BitBase(Lower& lower) noexcept
        : comm::Protocol<Lower>(lower)
    {}

    BitUpper<Lower>* next = nullptr;
    comm::TxJob* spawn = nullptr;
    comm::TxJob* watch = nullptr;
    int* watchDone = nullptr;
    int sends = 0;
    int rx = 0;
    bool bad = false;
    bool sawDoneBeforeRx = false;
    bitsery::custom::Reader* seen = nullptr;

    template <typename Payload>
    bool send(comm::TxJob& job, const Payload& payload, const BitParams& params)
    {
        ++sends;
        BitBaseHdr hdr{};
        hdr.prio = params.prio;
        return this->lower().send(job, comm::Frame{hdr, payload});
    }

    void onReceive(bitsery::custom::Reader& r);
};

template <typename Lower>
struct BitUpper : comm::Protocol<BitBase<Lower>> {
    explicit BitUpper(BitBase<Lower>& lower) noexcept
        : comm::Protocol<BitBase<Lower>>(lower)
    {}

    int sends = 0;
    int rx = 0;
    uint8_t tag = 0;
    uint8_t code = 0;
    uint8_t prio = 0;
    bitsery::custom::Reader* seen = nullptr;

    template <typename Payload>
    bool send(comm::TxJob& job, const Payload& payload, const UpParams& params)
    {
        ++sends;
        BitUpHdr hdr{};
        hdr.tag = params.tag;
        return this->lower().send(job, comm::Frame{hdr, payload}, BitParams{params.prio});
    }

    void onReceive(const BitRx& rxParams, bitsery::custom::Reader& r)
    {
        ++rx;
        seen = &r;
        prio = rxParams.prio;
        BitUpHdr hdr{};
        BitPdu pdu{};
        r.object(hdr);
        r.object(pdu);
        tag = hdr.tag;
        code = pdu.code;
    }
};

template <typename Lower>
void BitBase<Lower>::onReceive(bitsery::custom::Reader& r)
{
    ++rx;
    seen = &r;
    BitBaseHdr hdr{};
    r.object(hdr);
    if (r.adapter().error() != bitsery::ReaderError::NoError) {
        bad = true;
        return;
    }
    if (watch != nullptr && watchDone != nullptr) {
        sawDoneBeforeRx = watch->status() == comm::Job::Status::Ok && *watchDone == 1;
    }
    if (spawn != nullptr) {
        (void)this->requestTx(*spawn);
        spawn = nullptr;
    }
    if (next != nullptr) {
        const BitRx rxParams{hdr.prio};
        next->onReceive(rxParams, r);
    }
}

template <typename Port>
struct Stack {
    Port port;
    BitBase<Port> base;
    BitUpper<Port> upper;

    Stack()
        : base(port)
        , upper(base)
    {
        base.next = &upper;
    }
};

struct AppJob : comm::TxJob {
    static int alive;
    uint8_t tag = 0;
    explicit AppJob(comm::ITxJobOwner& owner) noexcept
        : comm::TxJob(owner)
    {
        ++alive;
    }
    ~AppJob() { --alive; }
};

int AppJob::alive = 0;

enum class Act : uint8_t {
    Send,
    None,
    Twice,
    Cross,
    Bad,
    Big,
    CancelBefore,
    CancelAfter,
    SubmitExtra,
    Retry,
};

template <typename Port>
struct Node : comm::ITxJobOwner {
    Stack<Port>* stack = nullptr;
    AppJob* job = nullptr;
    AppJob* extra = nullptr;
    Stack<Port>* other = nullptr;
    int ready = 0;
    int done = 0;
    int repost = 0;
    bool watchRelease = false;
    bool released = false;
    bool crossOwn = false;
    bool crossOther = true;
    comm::Job::Status last = comm::Job::Status::Idle;
    Act act = Act::Send;
    char log[8]{};
    int nlog = 0;

    void onTxReady(comm::TxJob& current) noexcept override
    {
        ++ready;
        const UpParams params{};
        const BitPdu pdu{};
        switch (act) {
        case Act::Send:
            (void)stack->upper.send(current, pdu, params);
            break;
        case Act::None:
            break;
        case Act::Twice:
            crossOwn = stack->upper.send(current, pdu, params);
            crossOther = stack->upper.send(current, pdu, params);
            break;
        case Act::Cross:
            crossOther = other->upper.send(current, pdu, params);
            crossOwn = stack->upper.send(current, pdu, params);
            break;
        case Act::Bad: {
            const BadPdu bad{};
            crossOwn = stack->upper.send(current, bad, params);
            break;
        }
        case Act::Big: {
            const BigPdu big{};
            crossOwn = stack->upper.send(current, big, params);
            break;
        }
        case Act::CancelBefore:
            crossOther = stack->upper.cancelTx(current);
            break;
        case Act::CancelAfter:
            crossOwn = stack->upper.send(current, pdu, params);
            crossOther = stack->upper.cancelTx(current);
            break;
        case Act::SubmitExtra:
            (void)stack->upper.send(current, pdu, params);
            (void)stack->upper.requestTx(*extra);
            break;
        case Act::Retry:
            crossOther = stack->upper.send(current, pdu, params);
            crossOwn = stack->upper.send(current, pdu, params);
            break;
        }
    }

    void onTxDone(comm::TxJob& current) noexcept override
    {
        ++done;
        last = current.status();
        if (nlog < 8) {
            log[nlog++] = static_cast<AppJob&>(current).tag;
        }
        if (watchRelease && stack != nullptr) {
            released = !stack->port.holds(current);
        }
        if (repost > 0) {
            --repost;
            (void)stack->upper.requestTx(current);
        }
    }
};

template <typename Port>
void arm(Node<Port>& node, Stack<Port>& stack, AppJob& job)
{
    node.stack = &stack;
    node.job = &job;
}

void testRequest()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob job{node};
    job.tag = 7;
    arm(node, stack, job);
    const int alive = AppJob::alive;
    check(stack.upper.requestTx(job), "submit");
    check(node.ready == 0 && node.done == 0, "no callback in request");
    check(job.status() == comm::Job::Status::Queued, "queued");
    check(stack.upper.sends == 0 && stack.base.sends == 0, "no frame yet");
    check(!stack.upper.requestTx(job), "busy");
    check(job.status() == comm::Job::Status::Queued && job.tag == 7, "busy unchanged");
    check(AppJob::alive == alive, "one job");
    check(!stack.port.isServicing(), "idle before close");
    check(stack.port.close(), "close");
    check(node.done == 1 && !job.isBusy() && job.status() == comm::Job::Status::Aborted, "abort delivers");
    check(!stack.port.isServicing() && !stack.port.holds(job) && !stack.port.isOpen(), "closed");
    check(!stack.upper.requestTx(job), "closed rejects");
    stack.port.tick(stack.base, 0);
    check(node.done == 1 && node.ready == 0, "closed tick idle");
    check(stack.port.close(), "close again");
    stack.port.tick(stack.base, 1);
    check(node.done == 1 && node.ready == 0, "repeat close idle");
}

void testSuccessAndFifo()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob a{node};
    AppJob b{node};
    a.tag = 'A';
    b.tag = 'B';
    arm(node, stack, a);
    arm(node, stack, b);
    check(stack.upper.requestTx(a) && stack.upper.requestTx(b), "fifo submit");
    stack.port.tick(stack.base, 0);
    check(node.ready == 1 && a.status() == comm::Job::Status::Active, "first active");
    check(b.status() == comm::Job::Status::Queued && node.done == 0, "second waits");
    check(stack.upper.sends == 1 && stack.base.sends == 1, "both levels");
    const uint8_t exp[] = {0xB3, 0xA5};
    check(stack.port.bits(0) == 16u && stack.port.size(0) == 2u, "wire size");
    check(std::memcmp(stack.port.data(0), exp, 2) == 0, "wire bytes");
    check(stack.port.slotJob(0) == &a, "slot bound");
    check(stack.port.complete(0, true), "complete");
    check(!stack.port.complete(0, true), "second complete");
    node.watchRelease = true;
    stack.port.tick(stack.base, 1);
    check(node.released, "slot freed before done");
    check(node.done == 1 && a.status() == comm::Job::Status::Ok && node.log[0] == 'A', "A done");
    check(b.status() == comm::Job::Status::Active && node.ready == 2, "B started");
    check(stack.port.slotJob(0) == &b, "slot reused");
    check(stack.port.complete(0, false), "B fail hw");
    stack.port.tick(stack.base, 2);
    check(node.done == 2 && b.status() == comm::Job::Status::Failed && node.log[1] == 'B', "B failed");
}

void testDeclineReuse()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> decline;
    Node<comm::MockTransport<1>> send;
    decline.act = Act::None;
    AppJob a{decline};
    AppJob b{send};
    a.tag = 'A';
    b.tag = 'B';
    arm(decline, stack, a);
    arm(send, stack, b);
    (void)stack.upper.requestTx(a);
    (void)stack.upper.requestTx(b);
    stack.port.tick(stack.base, 0);
    check(a.status() == comm::Job::Status::Failed && decline.done == 1, "decline");
    check(b.status() == comm::Job::Status::Queued && send.ready == 0, "budget spent");
    stack.port.tick(stack.base, 1);
    check(b.status() == comm::Job::Status::Active && send.ready == 1, "next tick");
    check(stack.port.close(), "close");
}

void testSendFaults()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob job{node};
    arm(node, stack, job);

    node.act = Act::Twice;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 0);
    check(node.crossOwn && !node.crossOther, "second send rejected");
    check(stack.port.size(0) == 2u && job.status() == comm::Job::Status::Active, "first send stands");
    (void)stack.port.complete(0, true);
    stack.port.tick(stack.base, 1);

    node.act = Act::Bad;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 2);
    check(!node.crossOwn && job.status() == comm::Job::Status::Failed, "bad value");
    check(stack.port.slotJob(0) == nullptr, "failed transmit unbound");

    node.act = Act::Big;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 3);
    check(!node.crossOwn && job.status() == comm::Job::Status::Failed, "oversize");

    stack.port.refuseNext();
    node.act = Act::Send;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 4);
    check(job.status() == comm::Job::Status::Failed && node.last == comm::Job::Status::Failed, "driver refuse");

    node.act = Act::Retry;
    stack.port.refuseNext();
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 5);
    check(!node.crossOther && node.crossOwn, "retry after refuse");
    check(stack.port.size(0) == 2u && job.status() == comm::Job::Status::Active, "retry accepted");
    check(stack.port.close(), "close");
}

void testCrossContext()
{
    Stack<comm::MockTransport<1>> a;
    Stack<comm::MockTransport<1>> b;
    Node<comm::MockTransport<1>> node;
    node.act = Act::Cross;
    node.other = &b;
    AppJob job{node};
    arm(node, a, job);
    (void)a.upper.requestTx(job);
    a.port.tick(a.base, 0);
    check(!node.crossOther && node.crossOwn, "foreign context");
    check(a.port.size(0) == 2u && b.port.size(0) == 0u, "frame on owner port");
    check(a.port.close(), "close");
}

void testCancelAndClose()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob job{node};
    arm(node, stack, job);
    (void)stack.upper.requestTx(job);
    check(stack.upper.cancelTx(job), "cancel queued");
    check(node.done == 0 && job.status() == comm::Job::Status::Aborted && job.isBusy() && node.ready == 0,
          "queued abort waits");
    stack.port.tick(stack.base, 0);
    check(node.done == 1 && !job.isBusy() && node.ready == 0, "queued abort delivered");
    check(!stack.upper.cancelTx(job), "cancel idle");

    node.act = Act::CancelBefore;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 0);
    check(node.ready == 1 && !node.crossOther && node.done == 2, "cancel inside ready");
    check(job.status() == comm::Job::Status::Failed, "no send is failed");

    node.act = Act::CancelAfter;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 1);
    check(node.crossOwn && !node.crossOther && job.status() == comm::Job::Status::Active, "active not cancelled");
    check(node.done == 2, "still in flight");
    (void)stack.port.complete(0, true);
    stack.port.tick(stack.base, 2);
    check(job.status() == comm::Job::Status::Ok && node.done == 3, "hw result stands");

    node.act = Act::Send;
    AppJob queued{node};
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 3);
    (void)stack.upper.requestTx(queued);
    check(!stack.upper.cancelTx(job), "cancel inflight");
    check(job.status() == comm::Job::Status::Active && node.done == 3, "inflight not delivered");
    check(stack.port.close(), "close");
    check(job.status() == comm::Job::Status::Aborted, "close aborts accepted");
    check(!stack.port.holds(job) && !stack.port.holds(queued), "slots released");
    check(!stack.port.isOpen(), "closed");
    check(queued.status() == comm::Job::Status::Aborted, "close queued");
    check(node.done == 5 && node.ready == 3, "abort delivers");
    stack.port.tick(stack.base, 4);
    check(node.done == 5 && node.ready == 3, "closed tick idle");
}

void testRepostAndExtra()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob job{node};
    AppJob extra{node};
    extra.tag = 'E';
    arm(node, stack, job);
    node.repost = 1;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 0);
    (void)stack.port.complete(0, true);
    stack.port.tick(stack.base, 1);
    check(node.done == 1 && node.ready == 2 && job.status() == comm::Job::Status::Active, "repost same tick");
    (void)stack.port.complete(0, true);
    stack.port.tick(stack.base, 2);

    node.act = Act::SubmitExtra;
    node.extra = &extra;
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 4);
    check(extra.status() == comm::Job::Status::Queued, "spawn waits a tick");
    (void)stack.port.complete(0, true);
    stack.port.tick(stack.base, 5);
    check(extra.status() == comm::Job::Status::Active, "spawn next tick");
    check(stack.port.close(), "close");
}

void testTimeoutAndReenter()
{
    Stack<comm::MockTransport<1>> stack;
    stack.port.setTimeout(10);
    Node<comm::MockTransport<1>> node;
    AppJob a{node};
    AppJob b{node};
    b.tag = 'B';
    arm(node, stack, a);
    (void)stack.upper.requestTx(a);
    stack.port.tick(stack.base, 0);
    (void)stack.upper.requestTx(b);
    stack.port.tick(stack.base, 10);
    check(a.status() == comm::Job::Status::Timeout && node.done == 1, "physical timeout");
    check(b.status() == comm::Job::Status::Active, "grant after timeout");
    check(stack.port.close(), "close");

    struct ReNode : comm::ITxJobOwner {
        Stack<comm::MockTransport<1>>* stack = nullptr;
        int done = 0;
        bool readyServicing = false;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            readyServicing = stack->port.isServicing();
            const UpParams params{};
            const BitPdu pdu{};
            (void)stack->upper.send(job, pdu, params);
        }
        bool closeOk = true;
        bool doneServicing = false;
        void onTxDone(comm::TxJob&) noexcept override
        {
            ++done;
            doneServicing = stack->port.isServicing();
            stack->port.tick(stack->base, 0);
            closeOk = stack->port.close();
        }
    };
    Stack<comm::MockTransport<1>> again;
    ReNode re;
    re.stack = &again;
    AppJob job{re};
    (void)again.upper.requestTx(job);
    again.port.tick(again.base, 0);
    (void)again.port.complete(0, true);
    again.port.tick(again.base, 1);
    check(re.readyServicing && re.doneServicing, "servicing in callbacks");
    check(!again.port.isServicing(), "servicing ended");
    check(re.done == 1 && !re.closeOk && again.port.isOpen(), "nested close ignored");
    check(again.port.close(), "close");

    struct CancelNode : comm::ITxJobOwner {
        Stack<comm::MockTransport<1>>* stack = nullptr;
        int done = 0;
        bool closeOk = true;
        void onTxReady(comm::TxJob&) noexcept override {}
        void onTxDone(comm::TxJob&) noexcept override
        {
            ++done;
            stack->port.tick(stack->base, 0);
            closeOk = stack->port.close();
        }
    };
    Stack<comm::MockTransport<1>> queued;
    CancelNode cancel;
    cancel.stack = &queued;
    AppJob waiting{cancel};
    check(queued.upper.requestTx(waiting), "queue for nested close");
    check(queued.upper.cancelTx(waiting), "cancel queued");
    check(cancel.done == 0 && waiting.isBusy(), "cancel has no callback");
    queued.port.tick(queued.base, 0);
    check(cancel.done == 1 && !cancel.closeOk && queued.port.isOpen(), "close during deliver");
    check(waiting.status() == comm::Job::Status::Aborted, "queued aborted");
    check(queued.port.close(), "close");
}

void testRx()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob job{node};
    arm(node, stack, job);
    (void)stack.upper.requestTx(job);
    stack.port.tick(stack.base, 0);
    (void)stack.port.complete(0, true);
    const uint8_t frame[] = {0xB3, 0xA5};
    check(stack.port.inject(frame, sizeof frame), "inject");
    stack.base.watch = &job;
    stack.base.watchDone = &node.done;
    stack.port.tick(stack.base, 1);
    check(stack.base.sawDoneBeforeRx, "done before rx");
    check(node.done == 1 && job.status() == comm::Job::Status::Ok, "done after rx");
    check(stack.base.seen == stack.upper.seen, "one reader");
    check(stack.upper.prio == 5 && stack.upper.tag == 0x13 && stack.upper.code == 0xA5, "rx fields");
    check(!stack.base.bad, "rx ok");

    const uint8_t more[] = {0x11, 0x22, 0x33, 0x44};
    for (uint8_t i = 0; i < 4u; ++i) {
        check(stack.port.inject(more + i, 1), "inject stream");
    }
    AppJob flow{node};
    (void)stack.upper.requestTx(flow);
    const int rxBefore = stack.base.rx;
    stack.port.tick(stack.base, 2);
    check(stack.base.rx == rxBefore + 2, "rx cap");
    check(stack.port.rxPending() == 2u, "rx left");
    check(flow.status() == comm::Job::Status::Active, "tx not starved");

    check(stack.port.complete(0, true), "free slot");
    stack.base.spawn = &job;
    const uint8_t one[] = {0x00};
    check(stack.port.inject(one, 1), "inject spawn");
    stack.port.tick(stack.base, 3);
    check(job.status() == comm::Job::Status::Active, "spawn same tick");
    check(stack.port.close(), "close");

    Stack<comm::MockTransport<1>> broken;
    check(broken.port.inject(nullptr, 0) == false, "empty inject rejected");
    const uint8_t nothing[] = {0};
    check(broken.port.inject(nothing, 0), "zero length");
    broken.port.tick(broken.base, 0);
    check(broken.base.bad && broken.upper.rx == 0, "bad header");
}

struct AltByte {
    uint8_t value = 0;
    template <typename S>
    void serialize(S& s)
    {
        s.value1b(value);
    }
};

void testAltAndSlots()
{
    struct One : comm::Protocol<comm::MockTransport<1>> {
        explicit One(comm::MockTransport<1>& port) noexcept
            : comm::Protocol<comm::MockTransport<1>>(port)
        {}
        AltByte got{};
        bool called = false;
        void onReceive(bitsery::custom::Reader& r)
        {
            called = true;
            r.object(got);
        }
    };
    static_assert(std::is_same<One::lower_type, comm::MockTransport<1>>::value, "same port type");

    comm::MockTransport<1> port;
    One alt{port};
    const uint8_t byte[] = {0x5A};
    check(port.inject(byte, 1), "alt inject");
    port.tick(alt, 0);
    check(alt.called && alt.got.value == 0x5A, "other upper");

    Stack<comm::MockTransport<2>> dual;
    Node<comm::MockTransport<2>> node;
    AppJob a{node};
    AppJob b{node};
    a.tag = 'A';
    b.tag = 'B';
    arm(node, dual, a);
    (void)dual.upper.requestTx(a);
    (void)dual.upper.requestTx(b);
    dual.port.tick(dual.base, 0);
    check(a.status() == comm::Job::Status::Active && b.status() == comm::Job::Status::Active, "two slots");
    check(dual.port.slotJob(0) == &a && dual.port.slotJob(1) == &b, "both bound");
    check(dual.port.complete(1, true), "finish B first");
    node.watchRelease = true;
    dual.port.tick(dual.base, 1);
    check(node.released && dual.port.slotJob(1) == nullptr, "B released");
    check(dual.port.slotJob(0) == &a, "A still bound");
    check(node.done == 1 && node.log[0] == 'B' && a.status() == comm::Job::Status::Active, "out of order");
    (void)dual.port.complete(0, true);
    dual.port.tick(dual.base, 2);
    check(node.log[1] == 'A' && node.done == 2, "A later");
}

void testLogicalList()
{
    struct Logical : comm::JobNet {
        comm::TxJob tx;
        explicit Logical(comm::ITxJobOwner& owner) noexcept
            : tx(owner)
        {}
    };
    struct NetOwner : comm::IJobOwner {
        int done = 0;
        void onDone(comm::Job&) noexcept override { ++done; }
    };
    struct TxOwner : comm::ITxJobOwner {
        int ready = 0;
        void onTxReady(comm::TxJob&) noexcept override { ++ready; }
        void onTxDone(comm::TxJob&) noexcept override {}
    };
    Stack<comm::MockTransport<1>> stack;
    TxOwner txOwner;
    comm::JobListNet<Logical> logical{50};
    Logical item{txOwner};
    NetOwner net;
    item.owner = &net;
    item.txn = 3;
    check(logical.submit(item), "logical submit");
    check(stack.upper.requestTx(item.tx), "tx submit");
    check(logical.cancel(item), "cancel logical");
    check(net.done == 0 && item.status() == comm::Job::Status::Aborted && item.isBusy(), "cancel waits");
    logical.tick(0);
    check(net.done == 1 && !item.isBusy() && item.tx.status() == comm::Job::Status::Queued, "lists independent");
    check(txOwner.ready == 0, "tx not started");
    check(stack.port.close(), "close");
}

struct TailPdu {
    uint8_t v = 1;
    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<2>(s, v);
    }
};

void testPartialReuse()
{
    Stack<comm::MockTransport<1>> stack;
    struct Owner : comm::ITxJobOwner {
        Stack<comm::MockTransport<1>>* stack = nullptr;
        int step = 0;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            const UpParams params{};
            if (step == 0) {
                const BitPdu pdu{};
                (void)stack->upper.send(job, pdu, params);
            } else {
                const TailPdu pdu{};
                (void)stack->upper.send(job, pdu, params);
            }
        }
        void onTxDone(comm::TxJob&) noexcept override {}
    };
    Owner owner;
    owner.stack = &stack;
    AppJob first{owner};
    check(stack.upper.requestTx(first), "long request");
    stack.port.tick(stack.base, 0);
    check(stack.port.size(0) == 2u && stack.port.data(0)[0] == 0xB3 && stack.port.data(0)[1] == 0xA5,
          "long tail");
    check(stack.port.complete(0, true), "complete long");
    stack.port.tick(stack.base, 1);
    owner.step = 1;
    AppJob second{owner};
    check(stack.upper.requestTx(second), "short request");
    stack.port.tick(stack.base, 2);
    check(stack.port.bits(0) == 10u && stack.port.size(0) == 2u, "short size");
    check(stack.port.data(0)[0] == 0xB3 && stack.port.data(0)[1] == 0x40, "short tail");
    check(stack.port.close(), "close");
}

void testLifetime()
{
    {
        comm::MockTransport<1> port;
        Node<comm::MockTransport<1>> node;
        {
            AppJob job{node};
            check(port.requestTx(job), "queue for drop");
        }
        check(port.isOpen(), "queued drop");
    }

    Stack<comm::MockTransport<1>> stack;
    struct Local : comm::ITxJobOwner {
        Stack<comm::MockTransport<1>>* stack = nullptr;
        AppJob* job = nullptr;
        bool destroyed = false;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            const UpParams params{};
            const BitPdu pdu{};
            (void)stack->upper.send(job, pdu, params);
        }
        void onTxDone(comm::TxJob&) noexcept override
        {
            check(stack->port.slotJob(0) == nullptr, "released before done");
            job->~AppJob();
            job = nullptr;
            destroyed = true;
        }
    };
    alignas(AppJob) unsigned char raw[sizeof(AppJob)];
    Local local;
    local.stack = &stack;
    auto* job = new (raw) AppJob{local};
    local.job = job;
    check(stack.upper.requestTx(*job), "arm lifetime");
    stack.port.tick(stack.base, 0);
    check(stack.port.holds(*job) && job->status() == comm::Job::Status::Active, "held");
    check(stack.port.complete(0, true), "complete lifetime");
    stack.port.tick(stack.base, 1);
    check(local.destroyed && stack.port.slotJob(0) == nullptr, "destroyed after release");
    check(stack.port.close(), "close");
}

struct WordBaseP {
    uint16_t id = 0x1234;
};
struct WordUpP {
    uint16_t seq = 0xABCD;
    uint16_t id = 0x1234;
};
struct WordBaseH {
    uint16_t id = 0;
    template <typename S>
    void serialize(S& s)
    {
        s.value2b(id);
    }
};
struct WordUpH {
    uint16_t seq = 0;
    template <typename S>
    void serialize(S& s)
    {
        s.value2b(seq);
    }
};
struct WordPdu {
    uint32_t word = 0xA1B2C3D4u;
    template <typename S>
    void serialize(S& s)
    {
        s.value4b(word);
    }
};

template <typename Lower>
struct WordBase : comm::Protocol<Lower> {
    explicit WordBase(Lower& lower) noexcept
        : comm::Protocol<Lower>(lower)
    {}
    template <typename Payload>
    bool send(comm::TxJob& job, const Payload& payload, const WordBaseP& params)
    {
        WordBaseH hdr{};
        hdr.id = params.id;
        return this->lower().send(job, comm::Frame{hdr, payload});
    }
    void onReceive(bitsery::custom::Reader&) {}
};

template <typename Lower>
struct WordUpper : comm::Protocol<WordBase<Lower>> {
    explicit WordUpper(WordBase<Lower>& lower) noexcept
        : comm::Protocol<WordBase<Lower>>(lower)
    {}
    template <typename Payload>
    bool send(comm::TxJob& job, const Payload& payload, const WordUpP& params)
    {
        WordUpH hdr{};
        hdr.seq = params.seq;
        return this->lower().send(job, comm::Frame{hdr, payload}, WordBaseP{params.id});
    }
};

void testWordStack()
{
    using Port = comm::MockTransport<1>;
    Port port;
    WordBase<Port> base{port};
    WordUpper<Port> upper{base};
    struct Owner : comm::ITxJobOwner {
        WordUpper<Port>* upper = nullptr;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            const WordPdu pdu{};
            const WordUpP params{};
            (void)upper->send(job, pdu, params);
        }
        void onTxDone(comm::TxJob&) noexcept override {}
    };
    Owner owner;
    owner.upper = &upper;
    AppJob job{owner};
    check(upper.requestTx(job), "word request");
    port.tick(base, 0);
    const uint8_t exp[] = {0x34, 0x12, 0xCD, 0xAB, 0xD4, 0xC3, 0xB2, 0xA1};
    check(port.bits(0) == 64u && port.size(0) == 8u, "word size");
    check(std::memcmp(port.data(0), exp, sizeof exp) == 0, "word bytes");
    check(port.close(), "close");
}

using Port1 = comm::MockTransport<1>;
using SampleFrame = comm::Frame<BitBaseHdr, BitPdu>;

struct SlotBuf {
    uint8_t data[16]{};
    size_t len = 0;
    size_t bits = 0;
};

template <typename T, typename = void>
struct HasClose : std::false_type {};

template <typename T>
struct HasClose<T, std::void_t<decltype(std::declval<T&>().close())>> : std::true_type {};

static_assert(!HasClose<comm::Transport<Port1>>::value, "Transport has no close");
static_assert(HasClose<Port1>::value, "MockTransport closes itself");
static_assert(sizeof(comm::FlagGuard) == sizeof(bool), "FlagGuard is one flag");
static_assert(!std::is_polymorphic<comm::FlagGuard>::value, "FlagGuard");
static_assert(sizeof(comm::Transport<Port1>) == sizeof(comm::JobList<comm::TxJob>) + 2u * sizeof(void*),
              "Transport has two fields");
static_assert(sizeof(comm::TxJob) == sizeof(comm::Job), "TxJob has no extra fields");
static_assert(!std::is_polymorphic<comm::TxSlot<SlotBuf>>::value, "TxSlot");
static_assert(!std::is_constructible<SampleFrame, BitBaseHdr, BitPdu&&>::value, "temporary payload");
static_assert(!std::is_constructible<SampleFrame, BitBaseHdr, const BitPdu&&>::value,
              "const temporary payload");
static_assert(!std::is_polymorphic<comm::TxJob>::value, "TxJob");
static_assert(!std::is_polymorphic<Port1>::value, "MockTransport");
static_assert(!std::is_convertible<comm::TxJob*, comm::Job*>::value, "job hidden");
static_assert(!std::is_convertible<comm::ITxJobOwner*, comm::IJobOwner*>::value, "owner hidden");
static_assert(!std::is_polymorphic<SampleFrame>::value, "Frame");
static_assert(!std::is_polymorphic<BitBase<Port1>>::value, "base proto");
static_assert(!std::is_polymorphic<BitUpper<Port1>>::value, "upper proto");
static_assert(!std::is_polymorphic<BitBaseHdr>::value, "header");
static_assert(!std::is_polymorphic<BitPdu>::value, "pdu");
static_assert(std::is_polymorphic<comm::ITxJobOwner>::value, "owner callback");
static_assert(!std::has_virtual_destructor<comm::ITxJobOwner>::value, "owner dtor");
static_assert(!std::has_virtual_destructor<comm::IJobOwner>::value, "job owner dtor");
static_assert(!std::is_base_of<comm::Protocol<Port1>, BitBaseHdr>::value, "header not protocol");

void testCloseKeepsResult()
{
    Stack<comm::MockTransport<1>> stack;
    Node<comm::MockTransport<1>> node;
    AppJob sent{node};
    AppJob waiting{node};
    arm(node, stack, sent);
    check(stack.upper.requestTx(sent), "accepted");
    stack.port.tick(stack.base, 0);
    check(stack.port.complete(0, true), "hw ok");
    check(stack.upper.requestTx(waiting), "still queued");
    check(stack.port.close(), "close");
    check(sent.status() == comm::Job::Status::Ok && waiting.status() == comm::Job::Status::Aborted, "kept ok");
    check(node.done == 2 && node.ready == 1 && !stack.port.holds(sent) && !stack.port.holds(waiting) &&
              !stack.port.isOpen() && !stack.port.isServicing(),
          "abort delivers");
    check(!stack.upper.requestTx(sent) && !stack.upper.requestTx(waiting), "closed rejects");
    stack.port.tick(stack.base, 1);
    check(node.done == 2 && node.ready == 1, "closed tick idle");
    check(stack.port.close(), "close again");
    stack.port.tick(stack.base, 2);
    check(node.ready == 1 && node.done == 2, "repeat close idle");
}

void testCancelFromDone()
{
    struct Owner : comm::ITxJobOwner {
        Stack<comm::MockTransport<1>>* stack = nullptr;
        comm::TxJob* other = nullptr;
        int ready = 0;
        int done = 0;
        bool cancelled = false;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            ++ready;
            const UpParams params{};
            const BitPdu pdu{};
            (void)stack->upper.send(job, pdu, params);
        }
        void onTxDone(comm::TxJob&) noexcept override
        {
            ++done;
            if (other != nullptr) {
                cancelled = stack->upper.cancelTx(*other);
                other = nullptr;
            }
        }
    };
    Stack<comm::MockTransport<1>> stack;
    Owner owner;
    owner.stack = &stack;
    AppJob a{owner};
    AppJob b{owner};
    owner.other = &b;
    check(stack.upper.requestTx(a) && stack.upper.requestTx(b), "pair");
    stack.port.tick(stack.base, 0);
    check(a.status() == comm::Job::Status::Active && b.status() == comm::Job::Status::Queued && owner.ready == 1,
          "one grant");
    check(stack.port.complete(0, true), "finish a");
    stack.port.tick(stack.base, 1);
    check(owner.cancelled && owner.done == 2 && b.status() == comm::Job::Status::Aborted && owner.ready == 1,
          "cancel from done");
    check(stack.port.close(), "close");
}

struct SilentUpper {
    void onReceive(bitsery::custom::Reader&) {}
};

/** Derived без shutdown: общий Transport его не требует. */
struct NoShutdown : comm::Transport<NoShutdown> {
    friend class comm::Transport<NoShutdown>;

    [[nodiscard]] bool isOpen() const noexcept { return false; }
    [[nodiscard]] size_t txSpace() const noexcept { return 0; }

    template <typename Frame>
    bool transmit(comm::TxJob&, const Frame&) noexcept
    {
        return false;
    }

    bool pollTx(comm::TxJob*&, comm::Job::Status&) noexcept { return false; }

    template <typename Fn>
    void receive(Fn&&)
    {}

    void onTick(MISC::time_t) noexcept {}
};

void testContract()
{
    NoShutdown port;
    SilentUpper upper;
    port.tick(upper, 0);
    check(true, "derived without shutdown");
}

void testDestroyDelivers()
{
    struct Direct : comm::ITxJobOwner {
        comm::MockTransport<1>* port = nullptr;
        int ready = 0;
        int done = 0;
        comm::Job::Status last = comm::Job::Status::Idle;

        void onTxReady(comm::TxJob& job) noexcept override
        {
            ++ready;
            const BitPdu pdu{};
            (void)port->send(job, pdu);
        }

        void onTxDone(comm::TxJob& job) noexcept override
        {
            ++done;
            last = job.status();
        }
    };

    Direct queuedOwner;
    AppJob queued{queuedOwner};
    {
        comm::MockTransport<1> port;
        check(port.requestTx(queued), "dtor queue");
        check(queuedOwner.done == 0, "dtor has not delivered yet");
    }
    check(queuedOwner.done == 1 && queued.status() == comm::Job::Status::Aborted && !queued.isBusy(),
          "dtor delivers queued");

    Direct live;
    AppJob sent{live};
    {
        comm::MockTransport<1> port;
        live.port = &port;
        SilentUpper upper;
        check(port.requestTx(sent), "dtor inflight");
        port.tick(upper, 0);
        check(live.ready == 1 && port.complete(0, true), "dtor hw ok");
        check(live.done == 0 && port.holds(sent), "result waits");
        check(port.close(), "close before dtor");
        check(live.done == 1 && live.last == comm::Job::Status::Ok && !sent.isBusy() && !port.holds(sent),
              "abort delivers ok");
        check(!port.isServicing() && !port.requestTx(sent), "closed rejects");
        check(!port.send(sent, BitPdu{}), "closed send has no grant");
    }
    check(live.done == 1 && live.last == comm::Job::Status::Ok, "dtor does not deliver twice");
}

void testFlagGuard()
{
    comm::FlagGuard flag;
    check(!flag.locked(), "unlocked");
    {
        std::lock_guard guard(flag);
        check(flag.locked(), "held by lock_guard");
    }
    check(!flag.locked(), "released at scope exit");
}

struct Probe : comm::Transport<Probe> {
    friend class comm::Transport<Probe>;

    bool open = true;
    bool accept = true;
    bool dropSpace = false;
    bool feedRx = false;
    size_t space = 1;
    comm::TxJob* pending = nullptr;
    comm::Job::Status pendingResult = comm::Job::Status::Ok;
    char log[8]{};
    int nlog = 0;

    [[nodiscard]] bool isOpen() const noexcept { return open; }
    [[nodiscard]] size_t txSpace() const noexcept { return open ? space : 0u; }

    template <typename Frame>
    bool transmit(comm::TxJob&, const Frame&) noexcept
    {
        if (!open || space == 0u) {
            return false;
        }
        --space;
        return true;
    }

    bool pollTx(comm::TxJob*& job, comm::Job::Status& result) noexcept
    {
        if (pending == nullptr) {
            return false;
        }
        job = pending;
        result = pendingResult;
        pending = nullptr;
        return true;
    }

    template <typename Fn>
    void receive(Fn&& fn)
    {
        if (!open || !feedRx) {
            return;
        }
        feedRx = false;
        const uint8_t byte = 0;
        bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{&byte, 1}};
        fn(reader);
    }

    void onTick(MISC::time_t) noexcept {}

    void mark(char step) noexcept
    {
        if (nlog < 8) {
            log[nlog++] = step;
        }
    }

    void stop() noexcept
    {
        open = false;
        this->abort();
    }
};

void testPhysicalReady()
{
    struct CountRx {
        int rx = 0;
        void onReceive(bitsery::custom::Reader&) { ++rx; }
    };

    comm::MockTransport<2> closed;
    check(closed.txSpace() == 2u, "open space");
    CountRx rx;
    const uint8_t frame[] = {0x11};
    check(closed.inject(frame, 1), "queue rx");
    check(closed.close(), "close free port");
    check(closed.txSpace() == 0u && closed.slotJob(0) == nullptr && closed.slotJob(1) == nullptr,
          "closed space is zero");
    closed.tick(rx, 0);
    check(rx.rx == 0 && closed.rxPending() == 1u, "closed receive is idle");

    struct SendOwner : comm::ITxJobOwner {
        comm::MockTransport<2>* port = nullptr;
        int ready = 0;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            ++ready;
            (void)port->send(job, BitPdu{});
        }
        void onTxDone(comm::TxJob&) noexcept override {}
    };
    comm::MockTransport<2> busy;
    SendOwner sendOwner;
    sendOwner.port = &busy;
    AppJob inflight{sendOwner};
    SilentUpper silent;
    check(busy.requestTx(inflight), "fill one slot");
    busy.tick(silent, 0);
    check(sendOwner.ready == 1 && busy.txSpace() == 1u, "one slot left");
    check(busy.close(), "close busy port");
    check(busy.txSpace() == 0u && !busy.holds(inflight), "closed after release");

    struct OrderOwner : comm::ITxJobOwner {
        Probe* port = nullptr;
        void onTxReady(comm::TxJob& job) noexcept override
        {
            port->mark('S');
            if (port->dropSpace) {
                port->space = 0;
                return;
            }
            if (!port->accept) {
                return;
            }
            (void)port->send(job, BitPdu{});
        }
        void onTxDone(comm::TxJob&) noexcept override { port->mark('D'); }
    };

    struct OrderRx {
        Probe* port = nullptr;
        int rx = 0;
        void onReceive(bitsery::custom::Reader&)
        {
            ++rx;
            port->mark('R');
        }
    };

    {
        Probe probe;
        OrderOwner owner;
        OrderRx upper;
        owner.port = &probe;
        upper.port = &probe;
        AppJob first{owner};
        AppJob second{owner};
        check(probe.requestTx(first), "order submit");
        probe.tick(upper, 0);
        check(probe.requestTx(second), "second queued");
        probe.pending = &first;
        probe.feedRx = true;
        probe.space = 1;
        probe.tick(upper, 1);
        check(probe.nlog == 4 && probe.log[0] == 'S' && probe.log[1] == 'D' && probe.log[2] == 'R' &&
                  probe.log[3] == 'S',
              "done then rx then ready");
        check(upper.rx == 1 && first.status() == comm::Job::Status::Ok &&
                  second.status() == comm::Job::Status::Active,
              "second after rx");
        probe.stop();
    }

    {
        Probe dry;
        OrderOwner owner;
        owner.port = &dry;
        dry.space = 0;
        AppJob held{owner};
        check(dry.requestTx(held) && dry.isOpen(), "open without resource");
        dry.tick(silent, 0);
        check(dry.nlog == 0 && held.status() == comm::Job::Status::Queued, "no ready without space");
        dry.space = 1;
        dry.tick(silent, 1);
        check(dry.nlog == 1 && dry.log[0] == 'S' && held.status() == comm::Job::Status::Active,
              "space returns");
        dry.stop();
    }

    {
        Probe shift;
        OrderOwner owner;
        owner.port = &shift;
        shift.space = 2;
        shift.dropSpace = true;
        AppJob lead{owner};
        AppJob trail{owner};
        check(shift.requestTx(lead) && shift.requestTx(trail), "shift pair");
        shift.tick(silent, 0);
        check(shift.nlog == 2 && shift.log[0] == 'S' && shift.log[1] == 'D', "one attempt");
        check(lead.status() == comm::Job::Status::Failed && trail.status() == comm::Job::Status::Queued,
              "later job sees new space");
        shift.stop();
    }

    {
        Probe cap;
        OrderOwner owner;
        owner.port = &cap;
        cap.space = 3;
        cap.accept = false;
        AppJob q0{owner};
        AppJob q1{owner};
        AppJob q2{owner};
        AppJob q3{owner};
        AppJob q4{owner};
        check(cap.requestTx(q0) && cap.requestTx(q1) && cap.requestTx(q2) && cap.requestTx(q3) &&
                  cap.requestTx(q4),
              "budget queue");
        cap.tick(silent, 0);
        check(cap.nlog == 6 && cap.space == 3u, "budget caps attempts");
        check(q0.status() == comm::Job::Status::Failed && q2.status() == comm::Job::Status::Failed, "tried");
        check(q3.status() == comm::Job::Status::Queued && q4.status() == comm::Job::Status::Queued, "left queued");
        cap.stop();
    }

    {
        Probe shut;
        OrderOwner owner;
        OrderRx upper;
        owner.port = &shut;
        upper.port = &shut;
        AppJob live{owner};
        AppJob waiting{owner};
        check(shut.requestTx(live), "live submit");
        shut.tick(upper, 0);
        check(shut.requestTx(waiting), "waiting submit");
        shut.pending = &live;
        shut.feedRx = true;
        shut.space = 1;
        shut.open = false;
        shut.tick(upper, 1);
        check(live.status() == comm::Job::Status::Ok && waiting.status() == comm::Job::Status::Queued,
              "closed tick delivers");
        check(upper.rx == 0 && shut.nlog == 2 && shut.log[0] == 'S' && shut.log[1] == 'D', "closed skips rx and ready");
        check(shut.txSpace() == 0u && !shut.requestTx(waiting), "closed rejects");
        shut.stop();
        check(waiting.status() == comm::Job::Status::Aborted && shut.log[2] == 'D', "abort waiting");
    }
}

struct EchoLower {
    int tx = 0;
    int cancel = 0;
    comm::TxJob* last = nullptr;

    bool requestTx(comm::TxJob& job) noexcept
    {
        ++tx;
        last = &job;
        return true;
    }

    bool cancelTx(comm::TxJob& job) noexcept
    {
        ++cancel;
        last = &job;
        return true;
    }
};

struct EchoUpper {
    int tag = 7;
};

template <typename Lower, typename Upper>
struct Pair : comm::Protocol<Lower, Upper> {
    Pair(Lower& lower, Upper& upper) noexcept
        : comm::Protocol<Lower, Upper>(lower, upper)
    {}

    Lower& low() noexcept { return this->lower(); }
    Upper& up() noexcept { return this->upper(); }
};

struct PairOwner : comm::ITxJobOwner {
    void onTxReady(comm::TxJob&) noexcept override {}
    void onTxDone(comm::TxJob&) noexcept override {}
};

void testProtocolUpper()
{
    static_assert(std::is_same<comm::Protocol<EchoLower>, comm::Protocol<EchoLower, void>>::value, "default");
    static_assert(!std::is_copy_constructible<comm::Protocol<EchoLower, void>>::value, "no copy");
    static_assert(!std::is_copy_constructible<Pair<EchoLower, EchoUpper>>::value, "no copy pair");

    EchoLower lower;
    EchoUpper upper;
    Pair<EchoLower, EchoUpper> pair{lower, upper};
    static_assert(std::is_same<Pair<EchoLower, EchoUpper>::lower_type, EchoLower>::value, "lower type");
    static_assert(std::is_same<Pair<EchoLower, EchoUpper>::upper_type, EchoUpper>::value, "upper type");
    check(&pair.low() == &lower, "lower ref");
    check(&pair.up() == &upper && pair.up().tag == 7, "upper ref");

    PairOwner owner;
    comm::TxJob job{owner};
    check(pair.requestTx(job) && lower.tx == 1 && lower.last == &job, "forward request");
    check(pair.cancelTx(job) && lower.cancel == 1 && lower.last == &job, "forward cancel");
}

} // namespace

int main()
{
    std::cout << "sizeof host Job=" << sizeof(comm::Job)
              << " TxJob=" << sizeof(comm::TxJob)
              << " TxSlot=" << sizeof(comm::TxSlot<SlotBuf>)
              << " FlagGuard=" << sizeof(comm::FlagGuard)
              << " Transport=" << sizeof(comm::Transport<comm::MockTransport<1>>)
              << " MockTransport=" << sizeof(comm::MockTransport<1>)
              << " Frame=" << sizeof(SampleFrame) << '\n';
    testRequest();
    testSuccessAndFifo();
    testDeclineReuse();
    testSendFaults();
    testCrossContext();
    testCancelAndClose();
    testCloseKeepsResult();
    testCancelFromDone();
    testRepostAndExtra();
    testTimeoutAndReenter();
    testRx();
    testAltAndSlots();
    testLogicalList();
    testWordStack();
    testPartialReuse();
    testLifetime();
    testContract();
    testDestroyDelivers();
    testFlagGuard();
    testPhysicalReady();
    testProtocolUpper();
    if (g_fail != 0) {
        std::cerr << g_fail << " failed\n";
        return 1;
    }
    std::cout << "OK stack\n";
    return 0;
}
