#include "app/nexApplication.hpp"
#include "examples/example2/app.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <limits>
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
    Status getStatus() override { return Status::OK; }
    void clearErrors() override {}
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
    // Synthetic header exercises the generic parser before the application ABI is chosen.
    constexpr uint8_t testHeader = 0xe0;
    const auto append = [&](uint8_t byte) { return framer.appendByte(byte, byte == testHeader); };

    CHECK(!append(testHeader));
    CHECK(!append(5));
    for (uint8_t byte : {0u, 0xffu, 0xffu, 0xffu, 0x22u})
        CHECK(!append(byte));
    CHECK(!append(0xff) && !append(0xff) && append(0xff));
    CHECK(framer.frame.length == 7);
    CHECK(framer.frame.payload[0] == 5);
    CHECK(framer.frame.payload[1] == 0 && framer.frame.payload[5] == 0x22);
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
    stream.rx = {0, 0, 1, 0xff, 0xff, 0xff, 0x66, 7, 0xff, 0xff, 0xff};
    CHECK(!gateway.receive(message, 1, 10, budget));
    CHECK(gateway.getStatus() == Status::RxMalformed);
    CHECK(gateway.receive(message, 1, 10, budget));
    CHECK(std::get<nex::msg::evPage>(message).page == 7);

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
    printLayout<nex::Command>("Command");
    printLayout<nex::Transaction>("Transaction");
    std::printf("Slot %zu/%zu\n", nex::detail::TransactionQueue::kSlotSize,
        nex::detail::TransactionQueue::kSlotAlignment);
    printLayout<nex::Message>("Message");
    printLayout<nex::Application>("Application");
}
