#include <cstdio>
#include <cstdlib>
#include <io/buffer.hpp>

using namespace io;
using S = Status;

#define CHECK(test)                                                                                \
    do {                                                                                           \
        if (!(test)) {                                                                             \
            std::fprintf(stderr, "%d: %s\n", __LINE__, #test);                                     \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)

// Verify the byte sequence across every short write, including writes with errors.
struct Sink final : IByteWriter {
    std::size_t next{}, limit = 1, calls{}, syncs{};
    S status = S::Ok;
    bool invalid{};
    Result<std::size_t> write(ConstBytes bytes) noexcept override {
        ++calls;
        CHECK(!bytes.empty());
        if (invalid)
            return {S::Ok, bytes.size() + 1};
        const auto count = std::min(limit, bytes.size());
        for (auto byte : bytes.first(count)) {
            CHECK(byte == std::uint8_t(next));
            ++next;
        }
        return {status, count};
    }
    S sync() noexcept override {
        ++syncs;
        return S::Ok;
    }
};

template <std::size_t N> void wrap() {
    Sink sink;
    StaticBufferedWriter<N> writer(sink);
    std::uint8_t input[N]{};
    for (std::size_t i = 0; i < N; ++i)
        input[i] = std::uint8_t(i);
    CHECK(writer.write(input).value == N && sink.calls == 0);
    sink.status = S::WouldBlock;
    for (std::size_t i = 0; i < 3 * N; ++i) {
        CHECK(writer.sync() == S::WouldBlock && !sink.syncs);
        CHECK(writer.pending() == N - 1);
        const auto byte = std::uint8_t(N + i);
        CHECK(writer.write({&byte, 1}).value == 1 && writer.pending() == N);
    }
    sink.status = S::Ok;
    CHECK(writer.sync() == S::Ok && sink.syncs == 1 && sink.next == 4 * N);
    CHECK(writer.pending() == 0);
}

void direct() {
    for (std::size_t accepted = 0; accepted <= 5; ++accepted) {
        Sink sink;
        StaticBufferedWriter<5> writer(sink);
        std::uint8_t data[]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
        sink.status = S::WouldBlock;
        sink.limit = accepted;
        auto r = writer.write(data);
        CHECK(r.status == S::WouldBlock && r.value == 5);
        CHECK(writer.pending() == 5 - accepted && sink.next == accepted);
        // Caller may overwrite all accepted bytes, including the pending suffix.
        std::memset(data, 0xff, r.value);
        sink.status = S::Ok;
        sink.limit = 2;
        r = writer.write({data + 5, 6});
        CHECK(r && r.value == 6 && writer.pending() == 1 + (10 - accepted) % 5);
        CHECK(writer.sync() == S::Ok && sink.next == 11);
    }
    Sink sink;
    StaticBufferedWriter<5> writer(sink);
    std::uint8_t data[]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    sink.limit = 5;
    CHECK(writer.write(data).value == 10 && sink.calls == 1 && writer.pending() == 5);
    CHECK(writer.flush() == S::Ok && sink.next == 10);
}

void singleBytes() {
    Sink sink;
    StaticBufferedWriter<7> writer(sink);
    for (unsigned i = 0; i < 512; ++i) {
        auto byte = std::uint8_t(i);
        auto r = writer.write({&byte, 1});
        CHECK(r && r.value == 1);
    }
    CHECK(writer.sync() == S::Ok && sink.next == 512);
}

int main() {
    singleBytes();
    direct();
    wrap<1>();
    wrap<7>();
    wrap<512>();
    Sink sink;
    StaticBufferedWriter<5> writer(sink);
    std::uint8_t data[]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    CHECK(writer.write({data, 5}).value == 5);
    sink.status = S::NoSpace;
    sink.limit = 3;
    CHECK(writer.flush() == S::NoSpace && writer.pending() == 2);
    CHECK(writer.write({data + 5, 3}).value == 3);
    // Only two contiguous bytes remain before wrap. Reject an impossible count.
    sink.invalid = true;
    CHECK(writer.flush() == S::DataError && writer.pending() == 5);
    sink.invalid = false;
    sink.status = S::Ok;
    sink.limit = 0;
    CHECK(writer.flush() == S::WouldBlock && writer.pending() == 5);
    sink.limit = 5;
    CHECK(writer.flush() == S::Ok && sink.next == 8);
    CHECK(writer.write({data + 8, 2}).value == 2);
    sink.status = S::Timeout;
    sink.limit = 1;
    CHECK(writer.flush() == S::Timeout && writer.pending() == 1);
    writer.discard();
    CHECK(writer.pending() == 0 && writer.write({data + 9, 1}).value == 1);
    CHECK(writer.flush() == S::Timeout && !writer.pending() && sink.next == 10);
}
