#include "nexFull.hpp"
#include "app/nexApplication.hpp"
#include "core/nexUserEventReader.hpp"
#include "examples/example2/app.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <limits>
#include <string>
#include <vector>

namespace {

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        std::abort(); \
    } \
} while (false)

class MockStream final : public BIF::IByteStream {
public:
    std::deque<uint8_t> rx;
    std::vector<uint8_t> tx;
    std::size_t writeBudget = 0;
    bool opened = true;
    Status status = Status::OK;

    std::size_t write(const uint8_t* data, std::size_t size) override {
        const auto count = opened ? std::min(size, writeBudget) : 0;
        tx.insert(tx.end(), data, data + count);
        writeBudget -= count;
        return count;
    }
    std::size_t read(uint8_t* data, std::size_t size) override {
        const auto count = opened ? std::min(size, rx.size()) : 0;
        for (std::size_t i = 0; i < count; ++i) {
            data[i] = rx.front();
            rx.pop_front();
        }
        return count;
    }
    std::size_t available() const override { return rx.size(); }
    std::size_t availableForWrite() const override { return writeBudget; }
    void purge() override { rx.clear(); }
    void purgeOutput() override {}
    void flush() override {}
    bool open(uint32_t baud) override { return opened = baud != 0; }
    void close() override { opened = false; }
    bool isOpen() override { return opened; }
    Status getStatus() override { return status; }
    void clearErrors() override { status = Status::OK; }
};

MISC::time_t ticks = 0;
MISC::time_t clockMs() noexcept { return ticks; }

class TrackedCommand final : public nex::Command {
public:
    TrackedCommand(unsigned& destructions, uint8_t value) noexcept
        : destructions_(destructions), value_(value) {}
    ~TrackedCommand() override { ++destructions_; }
    bool serialize(nex::TxFrame& frame) const noexcept override {
        frame.payload[0] = value_;
        frame.length = 1;
        return true;
    }
    NEX_COMMAND_SLOT(TrackedCommand)
private:
    unsigned& destructions_;
    uint8_t value_;
};

class LargeCommand final : public nex::Command {
public:
    bool serialize(nex::TxFrame&) const noexcept override { return false; }
    NEX_COMMAND_SLOT(LargeCommand)
private:
    uint8_t storage_[nex::detail::TransactionQueue::kMaxObjectSize]{};
};

void checkQueue() {
    using Queue = nex::detail::TransactionQueue;
    constexpr nex::Route route{2, 5};
    unsigned destructions = 0;
    {
        Queue queue;
        TrackedCommand first(destructions, 42);
        TrackedCommand last(destructions, 99);
        LargeCommand oversized;
        CHECK(!queue.push({}));
        CHECK(queue.getStatus() == Queue::Status::EmptyTransaction);
        CHECK(!queue.push({oversized, route}));
        CHECK(queue.getStatus() == Queue::Status::EmplaceFailed);
        for (std::size_t i = 0; i < Queue::kCapacity; ++i)
            CHECK(queue.push({first, route}));
        CHECK(!queue.push({first, route}));
        CHECK(queue.getStatus() == Queue::Status::Full);
        CHECK(&queue.peek()->command() != &first);
        queue.pop();
        CHECK(queue.push({last, route}));
        CHECK(queue.at(Queue::kCapacity) == nullptr);
        for (std::size_t i = 1; i < Queue::kCapacity; ++i) {
            nex::TxFrame frame;
            CHECK(queue.peek()->command().serialize(frame));
            CHECK(frame.payload[0] == 42);
            queue.pop();
        }
        nex::TxFrame frame;
        CHECK(queue.peek()->command().serialize(frame));
        CHECK(frame.payload[0] == 99);
    }
    CHECK(destructions == Queue::kCapacity + 3);
}

void checkApplication() {
    MockStream stream;
    nex::Application app(stream, {320, 240}, {clockMs, 20});
    app.requestCurrentPage();
    app.update();
    CHECK(stream.tx.empty());
    stream.writeBudget = 3;
    ++ticks;
    app.update();
    CHECK(stream.tx == (std::vector<uint8_t>{'s', 'e', 'n'}));
    stream.writeBudget = 6;
    stream.rx = {0x66, 3, 0xff, 0xff, 0xff};
    ++ticks;
    app.update();
    CHECK(stream.tx == (std::vector<uint8_t>{'s', 'e', 'n', 'd', 'm', 'e', 0xff, 0xff, 0xff}));
    CHECK(app.currentPage() == 3);
}

void checkExample2() {
    MockStream stream;
    nex::examples::TenButtonsApp app(stream, clockMs);
    stream.rx = {0x66, 0, 0xff, 0xff, 0xff, 0x65, 0, 4, 1, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.currentPage() == 0);
    CHECK(app.button_hits[0][3] == 1);
    stream.rx = {0x66, 1, 0xff, 0xff, 0xff, 0x65, 1, 10, 1, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.currentPage() == 1);
    CHECK(app.button_hits[1][9] == 1);
}

void checkStandardFrames() {
    // Each byte is delivered separately, including every possible split point.
    MockStream stream;
    nex::Gateway gateway(stream);
    nex::Message message;
    MISC::time_t now = 0;
    auto receive = [&](const std::vector<uint8_t>& bytes) {
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            stream.rx.push_back(bytes[i]);
            std::size_t budget = 1;
            CHECK(gateway.receive(message, now++, 10, budget) == (i + 1 == bytes.size()));
            CHECK(budget == 0);
        }
    };

    receive({0, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::Status>(message).status == nex::msg::Status::Code::Invalid_Instruction);
    receive({0, 0, 0, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::evSystem>(message).code == nex::msg::evSystem::Code::StartupPreamble);
    receive({0x65, 2, 5, 1, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::evTouch>(message).route == nex::Route(2, 5));
    receive({0x66, 0xff, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::evPage>(message).page == 0xff);
    for (uint8_t mode : {0x67u, 0x68u}) {
        receive({mode, 0xff, 0xff, 0xff, 0x01, 0, 0xff, 0xff, 0xff});
        CHECK(static_cast<uint8_t>(std::get<nex::msg::evTouchXY>(message).mode) == mode);
    }
    receive({0x71, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::getNumeric>(message).value == -1);
    receive({0x71, 0x78, 0x56, 0x34, 0x12, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::getNumeric>(message).value == 0x12345678);
    receive({0x71, 0, 0, 0, 0x80, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::getNumeric>(message).value == std::numeric_limits<int32_t>::min());
    for (uint8_t code : {0x86u, 0x87u, 0x88u, 0x89u}) {
        receive({code, 0xff, 0xff, 0xff});
        CHECK(static_cast<uint8_t>(std::get<nex::msg::evSystem>(message).code) == code);
    }
    for (uint8_t code : {0xfdu, 0xfeu}) {
        receive({code, 0xff, 0xff, 0xff});
        CHECK(static_cast<uint8_t>(std::get<nex::msg::evTransparent>(message).code) == code);
    }

    receive({0x70, 0xff, 0xff, 0xff});
    CHECK(std::get<nex::msg::getString>(message).length == 0);
    std::vector<uint8_t> maximum(nex::RxFrame::MAX_PAYLOAD + 1, 'x');
    maximum.front() = 0x70;
    maximum[1] = 0xff;
    maximum[2] = 0xff;
    maximum.insert(maximum.end(), 3, 0xff);
    receive(maximum);
    const auto& str = std::get<nex::msg::getString>(message);
    CHECK(str.length == nex::RxFrame::MAX_PAYLOAD);
    CHECK(static_cast<uint8_t>(str.chars[0]) == 0xff);
    CHECK(static_cast<uint8_t>(str.chars[1]) == 0xff);
    CHECK(str.chars[str.length - 1] == 'x' && str.chars[str.length] == '\0');
}

void checkLengthPrefixedFraming() {
    nex::RxFramer framer;
    // Exercise the longest payload and recovery at the wire boundary.
    constexpr uint8_t testHeader = nex::msg::evUser::Header;
    const auto append = [&](uint8_t byte) { return framer.appendByte(byte); };

    CHECK(!append(testHeader));
    CHECK(!append(4));
    for (uint8_t byte : {0u, 0xffu, 0xffu, 0xffu})
        CHECK(!append(byte));
    CHECK(!append(0xff) && !append(0xff) && append(0xff));
    CHECK(framer.frame.length == 6);
    CHECK(framer.frame.payload[0] == 4);
    CHECK(framer.frame.payload[1] == 0 && framer.frame.payload[4] == 0xff);
    CHECK(!append(testHeader) && !append(0));
    CHECK(!append(0xff) && !append(0xff) && append(0xff));
    CHECK(framer.frame.length == 2);

    const auto maxLength = std::min<unsigned>(255u, nex::RxFrame::MAX_PAYLOAD - 1u);
    CHECK(!append(testHeader) && !append(static_cast<uint8_t>(maxLength)));
    for (unsigned i = 0; i < maxLength; ++i)
        CHECK(!append(0xff));
    CHECK(!append(0xff) && !append(0xff) && append(0xff));
    CHECK(framer.frame.length == maxLength + 2u);

    if (nex::RxFrame::MAX_PAYLOAD <= 255) {
        CHECK(!append(testHeader));
        CHECK(!append(static_cast<uint8_t>(nex::RxFrame::MAX_PAYLOAD)));
        CHECK(framer.takeError() == nex::RxFramer::Error::Overflow);
        for (std::size_t i = 0; i < nex::RxFrame::MAX_PAYLOAD; ++i)
            CHECK(!append(0xff));
        CHECK(!append(0xff) && !append(0xff) && !append(0xff));
        CHECK(!framer.pending());
    }
    CHECK(!append(0x66) && !append(9));
    CHECK(!append(0xff) && !append(0xff) && append(0xff));
    CHECK(framer.frame.header == 0x66);
}

void checkRxRecovery() {
    using Status = nex::Gateway::Status;
    MockStream stream;
    nex::Gateway gateway(stream);
    nex::Message message;
    std::size_t budget = 256;

    stream.rx = {0x66, 1, 0xff, 0xff, 0x66, 2, 0xff, 0xff, 0xff};
    CHECK(!gateway.receive(message, 0, 10, budget));
    CHECK(gateway.getStatus() == Status::RxMalformed);
    CHECK(gateway.receive(message, 1, 10, budget));
    CHECK(std::get<nex::msg::evPage>(message).page == 2);

    stream.rx = {0x65, 2, 5, 2, 0xff, 0xff, 0xff};
    CHECK(!gateway.receive(message, 1, 10, budget));
    CHECK(gateway.getStatus() == Status::RxMalformed);
    for (const std::deque<uint8_t>& badPrefix : {
            std::deque<uint8_t>{0, 1}, std::deque<uint8_t>{0, 0, 1}}) {
        stream.rx = badPrefix;
        stream.rx.insert(stream.rx.end(), {0xff, 0xff, 0xff, 0x66, 7, 0xff, 0xff, 0xff});
        CHECK(!gateway.receive(message, 1, 10, budget));
        CHECK(gateway.getStatus() == Status::RxMalformed);
        CHECK(gateway.receive(message, 1, 10, budget));
        CHECK(std::get<nex::msg::evPage>(message).page == 7);
    }

    stream.rx = {0x71, 0x11};
    constexpr auto nearWrap = std::numeric_limits<MISC::time_t>::max() - 4;
    CHECK(!gateway.receive(message, nearWrap, 10, budget));
    CHECK(gateway.getStatus() == Status::OK);
    stream.rx = {0x66, 3, 0xff, 0xff, 0xff};
    CHECK(!gateway.receive(message, 5, 10, budget));
    CHECK(gateway.getStatus() == Status::RxTimeout);
    CHECK(gateway.receive(message, 5, 10, budget));
    CHECK(std::get<nex::msg::evPage>(message).page == 3);

    stream.rx = {0x70};
    stream.rx.insert(stream.rx.end(), nex::RxFrame::MAX_PAYLOAD + 1u, 'x');
    stream.rx.insert(stream.rx.end(), {0xff, 0xff, 0xff, 0x66, 4, 0xff, 0xff, 0xff});
    budget = stream.rx.size();
    CHECK(!gateway.receive(message, 6, 10, budget));
    CHECK(gateway.getStatus() == Status::RxOverflow);
    CHECK(gateway.receive(message, 6, 10, budget));
    CHECK(std::get<nex::msg::evPage>(message).page == 4);
}

void checkRxBudget() {
    MockStream stream;
    nex::Application app(stream, {320, 240}, {clockMs, 20});
    stream.rx.resize(NEX_RX_BYTE_BUDGET + 5, 0xff);
    app.update();
    CHECK(stream.rx.size() == 5);
}

class EventTestApp : public nex::FullUI<1> {
public:
    explicit EventTestApp(MockStream& stream) : nex::FullUI<1>(stream, {320, 240}, {clockMs, 20}) {}

    struct TestPage : nex::Page<1> {
        struct TestComponent : nex::Component {
            explicit TestComponent(TestPage& page)
                : Component(page, "n0", Type::Number, 1, false) {}
            const nex::attr::String<0> text{*this, nex::attr::Id::Txt};
            void onUserEvent(const nex::msg::evUserComp& e) noexcept override { last = e; }
            nex::msg::evUserComp last{};
        };
        explicit TestPage(nex::IAppUI& app) : Page(app, "page0", 0) {}
        void onUserEvent(const nex::msg::evUserComp&) noexcept override { ++pageEvents; }
        TestComponent component{*this};
        unsigned pageEvents = 0;
    };
    TestPage page{*this};
    unsigned globalEvents = 0;
    unsigned badRoutes = 0;
    unsigned responses = 0;
    std::string stringResponse;
    nex::msg::evUser lastGlobal{};
    nex::Route lastBadRoute{};

    void onUserEvent(const nex::msg::evUser& e) noexcept override {
        lastGlobal = e;
        ++globalEvents;
    }
    void onUnknownUserRoute(nex::Route route) noexcept override {
        ++badRoutes;
        lastBadRoute = route;
    }
    void onResponse(const nex::msg::getNumeric& value, nex::Route route, uint8_t tag) noexcept override {
        CHECK(value.value == 100 && route == nex::Route(0, 1) && tag == 5);
        ++responses;
    }
    void onResponse(const nex::msg::getString& value, nex::Route route, uint8_t tag) noexcept override {
        CHECK(route == nex::Route(0, 1) && tag == static_cast<uint8_t>(nex::attr::Id::Txt));
        stringResponse.assign(value.chars, value.length);
    }
};

void checkUserEvents() {
    MockStream stream;
    stream.writeBudget = 128;
    EventTestApp app(stream);
    static constexpr nex::Literal name{"n0"}, attribute{"val"};
    CHECK(app.tryEnqueue({nex::cmd::Get::numeric({nex::CompRef(name), attribute}),
        {0, 1}, 5, nex::Transaction::Kind::GetNumeric}));

    stream.rx = {0xa0, 0, 0xff, 0xff, 0xff, 0xa1, 2, 0, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.globalEvents == 1 && app.lastGlobal.length == 0);
    CHECK(app.page.pageEvents == 1 && app.responses == 0);

    constexpr bool fitsBinarySample = nex::msg::UserPayload::Capacity >= 6;
    if (fitsBinarySample) {
        stream.rx = {0xa1, 6, 0, 1, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    } else {
        stream.rx = {0xa1, 3, 0, 1, 0, 0xff, 0xff, 0xff};
    }
    stream.rx.insert(stream.rx.end(), {0x71, 100, 0, 0, 0, 0xff, 0xff, 0xff});
    app.update();
    CHECK(app.responses == 1);
    const auto& event = app.page.component.last;
    CHECK(event.route == nex::Route(0, 1) && event.length == (fitsBinarySample ? 4 : 1));
    nex::UserEventReader bytes(event);
    if (fitsBinarySample) {
        uint32_t word = 0;
        CHECK(bytes.readU32(word) && word == 0xffffff00u);
    } else {
        uint8_t zero = 55;
        CHECK(bytes.readU8(zero) && zero == 0);
    }
    CHECK(bytes.remaining() == 0);
    uint8_t missing = 55;
    CHECK(!bytes.readU8(missing) && missing == 55);

    stream.rx = {0xa1, 2, 0, 99, 0xff, 0xff, 0xff, 0xa1, 2, 1, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.badRoutes == 2 && app.lastBadRoute == nex::Route(1, 0));

    for (uint8_t length : {0u, 1u}) {
        stream.rx = {0xa1, length};
        if (length == 1)
            stream.rx.push_back(0xff);
        stream.rx.insert(stream.rx.end(), {0xff, 0xff, 0xff, 0xa0, 0, 0xff, 0xff, 0xff});
        app.update();
        CHECK(app.lastError().isAppError());
        app.update();
    }
    CHECK(app.globalEvents == 3 && app.page.pageEvents == 1 && app.badRoutes == 2);

    nex::msg::evUser sample{};
    sample.length = 4;
    std::fill_n(sample.data, sample.length, 0xff);
    nex::UserEventReader signedData(sample);
    int32_t value = 0;
    CHECK(signedData.readI32(value) && value == -1);
    nex::UserEventReader shorts(sample);
    uint16_t part = 0;
    CHECK(shorts.readU16(part) && part == 65535);
    const uint8_t* range = nullptr;
    CHECK(!shorts.readBytes(range, 3) && range == nullptr && shorts.remaining() == 2);
    CHECK(shorts.readBytes(range, 2) && *range == 0xff && shorts.remaining() == 0);
}

void checkTypedGetOrder() {
    MockStream stream;
    nex::FullApplication app(stream, {320, 240}, {clockMs, 20});
    MockStream anotherStream;
    nex::FullApplication another(anotherStream, {320, 240}, {clockMs, 20});
    CHECK(!another.get(app.sys[0]));

    app.sys[0] = 100;
    CHECK(app.get(app.sys[0]));
    app.sys[0] = 200;
    stream.writeBudget = 128;
    app.update();
    app.update();
    app.update();
    const std::vector<uint8_t> beforeResponse{
        's', 'y', 's', '0', '=', '1', '0', '0', 0xff, 0xff, 0xff,
        'g', 'e', 't', ' ', 's', 'y', 's', '0', 0xff, 0xff, 0xff};
    CHECK(stream.tx == beforeResponse);
    stream.rx = {0x71, 100, 0, 0, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(stream.tx == beforeResponse);
    app.update();
    const std::vector<uint8_t> lastSet{'s', 'y', 's', '0', '=', '2', '0', '0', 0xff, 0xff, 0xff};
    CHECK(stream.tx.size() == beforeResponse.size() + lastSet.size());
    CHECK(std::equal(lastSet.begin(), lastSet.end(), stream.tx.begin() + beforeResponse.size()));
}

class CallbackTestApp : public nex::FullApplication {
public:
    explicit CallbackTestApp(MockStream& stream)
        : nex::FullApplication(stream, {320, 240}, {clockMs, 20}), stream_(stream) {}

    std::vector<uint8_t> eventValues;
    std::vector<uint8_t> pages;
    bool checkedEnqueue = false;
    bool insideCallback = false;

    void onUserEvent(const nex::msg::evUser& e) noexcept override {
        CHECK(!insideCallback && e.length == 1);
        insideCallback = true;
        eventValues.push_back(e.data[0]);
        pages.push_back(currentPage());
        if (!checkedEnqueue) {
            checkedEnqueue = true;
            stream_.rx = {0x66, 2, 0xff, 0xff, 0xff};
            for (std::size_t i = 0; i < NEX_PENDING_EVENT_CAPACITY + 2; ++i)
                stream_.rx.insert(stream_.rx.end(), {0xa0, 1, static_cast<uint8_t>(i + 2),
                    0xff, 0xff, 0xff});
            stream_.writeBudget = 9;
            CHECK(get(sys[0]));
            CHECK(eventValues.size() == 1 && e.data[0] == 1);
            CHECK(currentPage() == 1);
        }
        insideCallback = false;
    }

private:
    MockStream& stream_;
};

void checkDeferredDispatch() {
    MockStream stream;
    CallbackTestApp app(stream);
    stream.rx = {0x66, 1, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.currentPage() == 1);

    for (std::size_t i = 0; i < nex::detail::TransactionQueue::kCapacity; ++i)
        app.requestCurrentPage();
    // Keep the FIFO full while update reads the first event, then allow one TX from the callback.
    stream.rx = {0xa0, 1, 1, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.checkedEnqueue && app.eventValues.size() == 1);
    for (std::size_t i = 0; i < NEX_PENDING_EVENT_CAPACITY + 3; ++i)
        app.update();
    CHECK(app.eventValues.size() == NEX_PENDING_EVENT_CAPACITY + 3);
    for (std::size_t i = 0; i < app.eventValues.size(); ++i) {
        CHECK(app.eventValues[i] == i + 1);
        CHECK(app.pages[i] == (i == 0 ? 1 : 2));
    }
}

void checkTxStallProgress() {
    MockStream stream;
    nex::Gateway gateway(stream);
    static constexpr nex::Literal sys0{"sys0"};
    CHECK(gateway.pushCommand(nex::cmd::assign::Numeric({nex::kEmptyLiteral, sys0}, 100)));
    stream.writeBudget = 1;
    CHECK(gateway.transmit(0, 10));
    stream.writeBudget = 1;
    CHECK(gateway.transmit(8, 10));
    CHECK(gateway.transmit(10, 10));
    CHECK(!gateway.transmit(18, 10));
    CHECK(gateway.getStatus() == nex::Gateway::Status::StreamTxError);
}

class CompletionTestApp : public nex::FullApplication {
public:
    explicit CompletionTestApp(MockStream& stream) : nex::FullApplication(stream, {320, 240}, {clockMs, 20}) {}
    std::vector<Result> results;
    std::vector<int32_t> responses;
    void onCompletion(const Completion& c) noexcept override { results.push_back(c.result); }
    void onResponse(const nex::msg::getNumeric& response, nex::Route route, uint8_t tag) noexcept override {
        Application::onResponse(response, route, tag);
        responses.push_back(response.value);
    }
};

void checkRecovery() {
    using Result = nex::Application::Result;
    using Status = nex::msg::Status;
    static_assert(Status::maskBit(Status::Code::Unrecognized_Header) == 0);
    static_assert(Status::maskBit(Status::Code::Success) == 2);

    MockStream stream;
    stream.writeBudget = 512;
    CompletionTestApp app(stream);

    CHECK(app.get(app.sys[0]));
    CHECK(app.get(app.sys[1]));
    app.sys[2] = 42;
    app.update();
    ticks += 20;
    app.update();
    CHECK(app.results == (std::vector<Result>{Result::Timeout}));
    CHECK(app.lastError().isAppError());
    CHECK(!app.get(app.sys[0]));
    stream.rx = {0x71, 99, 0, 0, 0, 0xff, 0xff, 0xff, 0x71, 99, 0, 0, 0, 0xff, 0xff, 0xff};
    app.update();
    app.update();
    CHECK(app.responses.empty());
    CHECK(app.results == (std::vector<Result>{Result::Timeout, Result::Cancelled, Result::Sent}));
    CHECK(app.lastError().isAppError());
    CHECK(app.resumeReadsAfterSync());

    CHECK(app.get(app.sys[0]));
    app.update();
    ticks += 20;
    stream.rx = {0x71, 7, 0, 0, 0, 0xff, 0xff, 0xff, 0x71, 7, 0, 0, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.responses == (std::vector<int32_t>{7}) && app.results.back() == Result::Success);
    CHECK(app.lastError().isAppError());

    app.clearErrors();
    CHECK(app.lastError().isOK());
    app.bkcmd = static_cast<nex::BkCmd>(9);
    CHECK(app.lastError().isAppError());
    CHECK(static_cast<nex::BkCmd>(app.bkcmd) == nex::BkCmd::OnFailure);
}

void checkNoReplayOnRxFault() {
    MockStream stream;
    stream.writeBudget = 256;
    CompletionTestApp app(stream);
    app.bkcmd.applyResponse({static_cast<int32_t>(nex::BkCmd::Always)});
    static constexpr nex::Literal sys0{"sys0"};
    const auto command = nex::cmd::assign::Numeric({nex::kEmptyLiteral, sys0}, 1,
        nex::Command::Op::Add);
    app.enqueue({command, {}});
    app.update();
    const std::size_t written = stream.tx.size();
    stream.status = BIF::IByteStream::Status::DataError;
    app.update();
    app.update();
    CHECK(app.results.back() == nex::Application::Result::RxError);
    CHECK(stream.tx.size() == written);
}

void checkUncorrelatedAcknowledgement() {
    using Result = nex::Application::Result;
    MockStream stream;
    stream.writeBudget = 256;
    CompletionTestApp app(stream);
    app.bkcmd.applyResponse({static_cast<int32_t>(nex::BkCmd::Always)});
    app.sys[0] = 9;
    app.update();

    static constexpr nex::Literal sys1{"sys1"};
    const auto command = nex::cmd::assign::Numeric({nex::kEmptyLiteral, sys1}, 10);
    app.enqueue({command, {}});
    stream.rx = {0x01, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.results == (std::vector<Result>{Result::Sent, Result::Sent}));

    CHECK(app.get(app.sys[1]));
    stream.rx = {0x1a, 0xff, 0xff, 0xff, 0x71, 10, 0, 0, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.results.back() == Result::Success && app.lastError().status ==
        nex::msg::Status::Code::Invalid_VarName_Attr);
    app.enqueue({command, {}});
    stream.rx = {0x01, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.results.back() == Result::Success);
}

void checkMirrors() {
    MockStream stream;
    stream.writeBudget = 256;
    EventTestApp app(stream);
    stream.rx = {0x66, 0, 0xff, 0xff, 0xff};
    app.update();
    nex::attr::Num<int32_t> number(app.page.component, nex::attr::Id::Val);
    CHECK(number.mirrorState() == nex::MirrorState::Unknown);
    number = 1;
    number = 2;
    CHECK(number.mirrorState() == nex::MirrorState::Pending);
    app.update();
    CHECK(static_cast<int32_t>(number) == 2 && number.mirrorState() == nex::MirrorState::Pending);
    app.update();
    CHECK(number.mirrorState() == nex::MirrorState::Sent);
    const auto written = stream.tx.size();
    number.applyValue(3);
    CHECK(number.mirrorState() == nex::MirrorState::Confirmed && stream.tx.size() == written);

    nex::attr::String<16> label(app.page.component, nex::attr::Id::Txt);
    label.set("first");
    label.set("second");
    app.update();
    const std::string wire(stream.tx.begin(), stream.tx.end());
    CHECK(wire.find("n0.txt=\"first\"") < wire.find("n0.txt=\"second\""));
    CHECK(label.mirrorState() == nex::MirrorState::Sent);
}

void checkRequestSession() {
    MockStream stream;
    stream.writeBudget = 128;
    EventTestApp app(stream);
    CHECK(!app.get(app.page.component.text));
    stream.rx = {0x66, 0, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.get(app.page.component.text));
    stream.rx = {0x70, 'a', 0, 'b', 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.stringResponse == std::string("a\0b", 3));

    CHECK(app.get(app.page.component.text));
    stream.rx = {0x88, 0xff, 0xff, 0xff, 0x70, 'x', 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.lastError().isAppError() && app.stringResponse == std::string("a\0b", 3));
    CHECK(!app.get(app.page.component.text));
    CHECK(app.resumeReadsAfterSync());
    CHECK(app.get(app.page.component.text));
}

void checkServiceUnavailable() {
    MockStream stream;
    nex::Application app(stream, {320, 240}, {clockMs, 20});
    static constexpr nex::Literal sys0{"sys0"};
    const auto command = nex::cmd::assign::Numeric({nex::kEmptyLiteral, sys0}, 1);
    CHECK(!app.tryEnqueue({command, {}, 0, nex::Transaction::Kind::RawDataRx}));
    CHECK(!app.tryEnqueue({command, {}, 0, nex::Transaction::Kind::TransparentTx}));
    CHECK(nex::appErrorReporter(app.lastError()) == nex::AppError::ServiceUnavailable);
    stream.writeBudget = 128;
    app.requestCurrentPage();
    app.update();
    CHECK(stream.tx == (std::vector<uint8_t>{'s', 'e', 'n', 'd', 'm', 'e', 0xff, 0xff, 0xff}));
}

template<class T>
void printLayout(const char* name) {
    std::printf("%s %zu/%zu\n", name, sizeof(T), alignof(T));
}

} // namespace

int main() {
    checkQueue();
    checkApplication();
    checkExample2();
    checkStandardFrames();
    checkLengthPrefixedFraming();
    checkRxRecovery();
    checkRxBudget();
    checkUserEvents();
    checkTypedGetOrder();
    checkDeferredDispatch();
    checkTxStallProgress();
    checkRecovery();
    checkNoReplayOnRxFault();
    checkUncorrelatedAcknowledgement();
    checkMirrors();
    checkRequestSession();
    checkServiceUnavailable();
    printLayout<nex::Command>("Command");
    printLayout<nex::Transaction>("Transaction");
    std::printf("Slot %zu/%zu\n", nex::detail::TransactionQueue::kSlotSize,
        nex::detail::TransactionQueue::kSlotAlignment);
    printLayout<nex::Message>("Message");
    printLayout<nex::Application>("Event Application");
    printLayout<nex::FullApplication>("Full Application");
    printLayout<nex::detail::RequestSession>("RequestSession");
}
