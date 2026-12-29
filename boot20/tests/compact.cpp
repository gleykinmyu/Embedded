#include <iostream>
#include <string>
#include "fixture.hpp"
#include <boot/channel.hpp>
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
    template<bool R>
    void pump(Compact<128, R>& link, ConstBytes bytes) {
        input = bytes;
        output.clear();
        while (!input.empty() || link.pending())
            assert(link.poll(*this) == Status::Ok);
    }
    template<bool R>
    uint8_t request(Compact<128, R>& link, Command cmd, uint32_t offset = 0, ConstBytes data = {},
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
    // Recover at every possible header alignment without reconnecting.
    Buffer info{165, 1, 0, 0, 0, 0, 0};
    auto crc = compact::crc(info);
    info.push_back(uint8_t(crc));
    info.push_back(uint8_t(crc >> 8));
    for (unsigned n = 1; n <= 6; ++n) {
        Buffer noise(n, 0);
        noise.insert(noise.end(), info.begin(), info.end());
        noise.insert(noise.end(), info.begin(), info.end());
        pipe.pump(a, noise);
        assert(pipe.output.size() == 44 && !a.partial());
    }
    Buffer invalid{165, 3, 0, 0, 0, 1, 255};
    invalid.insert(invalid.end(), info.begin(), info.end());
    // Invalid length followed by a marker in the next request.
    pipe.pump(a, invalid);
    assert(pipe.output.size() == 22);
    CompactChannel<> channel(manager, 1, pipe);
    uint32_t now = UINT32_MAX - 50;
    auto clock = [&] { return now; };
    pipe.input = ConstBytes(info).first(3);
    assert(channel.step(clock) && channel.busy());
    now += 250;
    assert(!channel.step(clock) && !channel.busy());
    auto data = flash.app;
    data[0] = 42;
    std::copy(info.begin(), info.end(), data.begin() + 10); // Embedded marker is payload.
    auto m = make(data);
    {
        Flash target;
        SingleSlot testSlot(target, auth);
        UpdateManager<128, true> owner(testSlot);
        Compact<128, true> link(owner, 1), other(owner, 2);
        Buffer tag(12, 42), header = tag;
        header.insert(header.end(), m.begin(), m.end());
        assert(pipe.request(a, BeginTagged, data.size(), header) == 3);
        assert(pipe.request(link, Info) == 0 && (pipe.output[19] & 64));
        assert(pipe.request(link, BeginTagged, data.size(), header) == 0);
        assert(pipe.request(link, Write, 0, ConstBytes(data).first(128)) == 0);
        const auto left = target.budget;
        assert(pipe.request(other, Resume, data.size(), tag) == 5);
        assert(pipe.request(link, Resume, data.size() - 1, tag) == 5);
        assert(pipe.request(link, Resume, data.size(), Buffer(12, 41)) == 5);
        assert(pipe.request(link, Resume, data.size(), tag) == 0);
        assert(compact::get(pipe.output.data() + 2) == 128 && target.budget == left);
        assert(pipe.request(link, Write, 128, ConstBytes(data).last(7)) == 0);
        assert(pipe.request(link, Finish) == 0 && testSlot.bootable());
        assert(pipe.request(link, Close) == 0);
        assert(pipe.request(link, Begin, data.size(), m) == 0);
        assert(pipe.request(link, Resume, data.size(), tag) == 5);
        assert(pipe.request(link, Abort) == 0);
        CompactChannel<128, true> retained(owner, 1, pipe);
        uint32_t t = UINT32_MAX - 123;
        auto ticks = [&] { return t; };
        Buffer begin{165, 9, uint8_t(data.size()), 0, 0, 0, uint8_t(header.size())};
        begin.insert(begin.end(), header.begin(), header.end());
        auto sum = compact::crc(begin);
        begin.push_back(uint8_t(sum));
        begin.push_back(uint8_t(sum >> 8));
        pipe.input = begin;
        while (!pipe.input.empty() || retained.busy())
            assert(retained.step(ticks));
        t += 89999;
        assert(!retained.step(ticks) && owner.resumable());
        ++t;
        assert(!retained.step(ticks) && !owner.busy());
    }
    assert(pipe.request(a, Info) == 0 && pipe.output[10] == 128 &&
           compact::get(pipe.output.data() + 11) == 407);
    assert(pipe.request(a, Begin, data.size(), m, true) == 6 && flash.budget == 10000);
    assert(pipe.request(a, Begin, data.size() - 1, m) == 3 && flash.budget == 10000);
    assert(!manager.busy());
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
    assert(manager.busy() && manager.activeOwner() == 1);
    assert(pipe.request(a, Abort) == 2 && manager.owns(1) && slot.bootable());
    assert(pipe.request(b, Close) == 5);
    assert(pipe.request(a, Close) == 0 && !manager.owns(1) && slot.bootable());
    a.reset();
    assert(manager.confirm() == Status::Unsupported);
    assert(pipe.request(b, Begin, data.size(), m) == 0);
    assert(pipe.request(b, Abort) == 0 && !slot.bootable());
    assert(pipe.request(a, Begin, data.size(), m) == 0);
    pipe.input = first;
    pipe.status = Status::NotOpen;
    assert(a.poll(pipe) == Status::NotOpen && !manager.owns(1));
    assert(!slot.bootable());
    pipe.status = Status::WouldBlock;
    assert(pipe.request(a, Begin, data.size(), m) == 0);
    assert(pipe.request(a, Close) == 2);
    assert(pipe.request(a, Write, 0, first) == 0);
    assert(pipe.request(a, Write, 128, ConstBytes(data).last(7)) == 0);
    assert(pipe.request(a, Finish) == 0);
    Buffer activate{165, 6, 0, 0, 0, 0, 0};
    auto check = compact::crc(activate);
    activate.push_back(uint8_t(check));
    activate.push_back(uint8_t(check >> 8));
    pipe.input = activate;
    now = 301;
    while (!pipe.input.empty())
        assert(channel.step(clock));
    assert(channel.activating() && channel.busy() && !channel.handoffReady());
    assert(manager.cancel(1) == Status::NotReady && manager.close(1) == Status::NotReady);
    a.reset();
    assert(manager.progress().state == State::Activated && slot.bootable());
    assert(manager.busy() && manager.activeOwner() == 1);
    channel.reset();
    assert(!channel.handoffReady());
    assert(!channel.handoffExpired(now + 14999));
    assert(channel.handoffExpired(now + 15000));
    assert(pipe.request(b, Begin, data.size(), m) == 5);
}
