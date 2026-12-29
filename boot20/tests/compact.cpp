#include <iostream>
#include <string>
#include "fixture.hpp"
#include <boot/compact.hpp>
#include <vector>
using namespace boot;
using Buffer = std::vector<uint8_t>;
struct Pipe final : io::IByteStream {
    ConstBytes input;
    Buffer output;
    Status status = Status::WouldBlock;
    io::Result<size_t> read(io::Bytes dst) noexcept override {
        auto n = std::min({input.size(), dst.size(), size_t(3)});
        std::copy_n(input.begin(), n, dst.begin());
        input = input.subspan(n);
        return {status, n};
    }
    io::Result<size_t> write(ConstBytes data) noexcept override {
        output.push_back(data[0]);
        return {Status::WouldBlock, 1};
    }
    Status sync() noexcept override { return Status::Ok; }
    void pump(Compact<>& link, ConstBytes bytes) {
        input = bytes;
        output.clear();
        while (!input.empty() || link.pending())
            assert(link.poll(*this) == Status::Ok);
    }
    uint8_t request(Compact<>& link, Command cmd, uint32_t offset = 0, ConstBytes data = {},
                    bool bad = false) {
        Buffer b(7);
        b[0] = 165;
        b[1] = uint8_t(cmd);
        compact::put(b.data() + 2, offset);
        b[6] = data.size();
        b.insert(b.end(), data.begin(), data.end());
        auto c = compact::crc(b);
        b.push_back(c);
        b.push_back((c >> 8) ^ bad);
        pump(link, b);
        assert(output.size() == (cmd == Command::Info ? 22 : 11));
        assert(output[1] == (b[1] | 128));
        auto n = output.size() - 2;
        assert(compact::crc(ConstBytes(output).first(n)) == (output[n] | output[n + 1] << 8));
        return output[7];
    }
};

static int bridge() {
    Flash flash;
    Auth auth;
    SingleSlot slot(flash, auth);
    UpdateManager<> m(slot);
    Compact<> c(m, 1);
    Pipe p;
    std::string s;
    while (std::cin >> s) {
        Buffer b;
        for (size_t i = 0; i < s.size(); i += 2)
            b.push_back(std::stoi(s.substr(i, 2), nullptr, 16));
        p.pump(c, b);
        for (auto x : p.output)
            printf("%02x", x);
        puts("");
        fflush(stdout);
    }
    return !slot.bootable();
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--bridge")
        return bridge();
    Flash flash;
    Auth auth;
    SingleSlot slot(flash, auth);
    UpdateManager<> manager(slot);
    Compact<> a(manager, 1), b(manager, 2);
    Pipe pipe;
    using enum Command;
    auto data = flash.app;
    data[0] = 42;
    auto m = make(data);
    assert(pipe.request(a, Info) == 0 && pipe.output[10] == 128 &&
           compact::get(pipe.output.data() + 11) == 407);
    assert(pipe.request(a, Begin, data.size(), m, true) == 6 && flash.budget == 10000);
    assert(pipe.request(a, Begin, data.size() - 1, m) == 3 && flash.budget == 10000);
    assert(pipe.request(a, Begin, data.size(), m) == 0);
    auto budget = flash.budget;
    assert(pipe.request(b, Begin, data.size(), m) == 5 && pipe.request(b, Abort) == 5);
    b.reset();
    assert(pipe.request(a, Begin, data.size(), m) == 5 && flash.budget == budget);
    auto first = ConstBytes(data).first(128);
    assert(pipe.request(a, Write, 0, first) == 0);
    assert(pipe.request(a, Write, 0, first) == 0 && flash.budget == budget - 128);
    data[1] = 1;
    assert(pipe.request(a, Write, 0, first) == 4);
    data[1] = 0;
    assert(pipe.request(a, Write, UINT32_MAX, first) == 4);
    assert(pipe.request(a, Finish) == 2 && pipe.request(a, Activate) == 2);
    assert(pipe.request(a, Write, 128, ConstBytes(data).last(7)) == 0);
    assert(pipe.request(a, Finish) == 0 && pipe.request(a, Finish) == 0);
    assert(pipe.request(a, Activate) == 0 && flash.app == data);
    a.reset();
    assert(manager.confirm() == Status::Unsupported);
    assert(pipe.request(b, Begin, data.size(), m) == 0);
    assert(pipe.request(b, Abort) == 0 && !slot.bootable());
    assert(pipe.request(a, Begin, data.size(), m) == 0);
    pipe.input = first;
    pipe.status = Status::NotOpen;
    assert(a.poll(pipe) == Status::NotOpen && !manager.owns(1));
    assert(!slot.bootable());
}
