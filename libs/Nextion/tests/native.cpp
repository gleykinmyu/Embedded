#include "app/nexApplication.hpp"
#include "examples/example2/app.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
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

template<class T>
void printLayout(const char* name) {
    std::printf("%s %zu/%zu\n", name, sizeof(T), alignof(T));
}

} // namespace

int main() {
    checkQueue();
    checkApplication();
    checkExample2();
    printLayout<nex::Command>("Command");
    printLayout<nex::Transaction>("Transaction");
    std::printf("Slot %zu/%zu\n", nex::detail::TransactionQueue::kSlotSize,
        nex::detail::TransactionQueue::kSlotAlignment);
    printLayout<nex::Message>("Message");
    printLayout<nex::Application>("Application");
}
