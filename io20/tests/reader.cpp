#include <cstdio>
#include <cstdlib>
#include <io/buffer.hpp>

using namespace io;
using S = Status;

static void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "reader.cpp:%d\n", line);
        std::abort();
    }
}
#define CHECK(expr) check((expr), __LINE__)

struct Source final : IByteReader {
    std::size_t capacity{}, limit{}, next{}, calls{};
    S status = S::Ok;
    std::uint8_t *target = nullptr;

    Result<std::size_t> read(Bytes dst) noexcept override {
        CHECK(dst.size() == capacity);
        ++calls;
        target = dst.data();
        for (auto &byte : dst.first(std::min(limit, capacity)))
            byte = std::uint8_t(next++);
        return {status, limit};
    }
};

static void boundaries() {
    Source s;
    s.capacity = s.limit = 8;
    StaticBufferedReader<8> reader(s);
    std::uint8_t data[17]{};
    s.status = S::EndOfStream;
    auto r = reader.read({data, 8});
    CHECK(r && r.value == 8 && s.target == data && !reader.available());
    CHECK(reader.read({}).status == S::Ok);
    r = reader.read(data);
    CHECK(r.status == S::EndOfStream && !r.value && s.calls == 1);

    s.status = S::IoError;
    s.limit = 3;
    r = reader.read(data);
    CHECK(r.status == S::IoError && r.value == 3 && s.calls == 2);
    CHECK(data[0] == 8 && data[2] == 10);
    s.limit = 1;
    CHECK(reader.read({data, 1}).value == 1);
    reader.discard();
    s.limit = 8;
    CHECK(reader.read({data, 2}).value == 2 && reader.available() == 6);
    reader.discard();
    s.status = S::Ok;
    s.limit = 0;
    CHECK(reader.read(data).status == S::WouldBlock);
    s.limit = 9;
    CHECK(reader.read(data).status == S::DataError && reader.available() == 0);
    s.limit = 8;
    r = reader.read(data);
    CHECK(r && r.value == 17 && reader.available() == 7);
    s.limit = 0;
    s.status = S::Timeout;
    r = reader.read(data);
    CHECK(r.status == S::Timeout && r.value == 7 && !reader.available());
}

int main() {
    boundaries();
    // All alignments and copy tails, with and without a direct block after cached bytes.
    for (std::size_t size = 1; size <= 33; ++size) {
        for (std::size_t chunk = 1; chunk <= size; ++chunk) {
            Source s;
            s.capacity = size;
            s.limit = chunk;
            std::uint8_t cache[34], out[100];
            BufferedReader reader(s, {cache + 1, size});
            std::size_t next = 0;
            for (std::size_t n = 0; n <= 96; ++n) {
                std::memset(out, 0xaa, sizeof out);
                auto r = reader.read({out + 1, n});
                CHECK(r && r.value == n && out[0] == 0xaa && out[n + 1] == 0xaa);
                for (std::size_t i = 1; i <= n; ++i)
                    CHECK(out[i] == std::uint8_t(next++));
                CHECK(s.next == next + reader.available());
            }
        }
    }
}
