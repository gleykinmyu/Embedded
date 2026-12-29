// Link with probe.cpp without LTO so the compiler cannot fold repeated calls.
#include <cobs/codec.hpp>
#include <chrono>
#include <cstdio>

std::uint32_t checksum(cobs::Input) noexcept;
using Rx = cobs::Receiver<256>;
cobs::Result packFrame(cobs::Input, cobs::Output) noexcept;
cobs::Result unpackBody(cobs::Input, cobs::Output) noexcept;
cobs::Event receive(Rx&, cobs::Input) noexcept;

template<class F>
void measure(const char* name, F operation) {
    constexpr unsigned count = 200000;
    auto start = std::chrono::steady_clock::now();
    std::size_t total = 0;
    for (unsigned i = 0; i < count; ++i)
        total += operation();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf("%s %.1f ns/call, sum %zu\n", name,
                std::chrono::duration<double, std::nano>(elapsed).count() / count, total);
}
int main() {
    std::array<std::uint8_t, 256> input{}, decoded{};
    for (unsigned i = 0; i < input.size(); ++i)
        input[i] = std::uint8_t(i);
    std::array<std::uint8_t, cobs::maxFrameSize(256).value> wire{};
    Rx rx;
    measure("CRC32", [&] { return checksum(input); });
    measure("encodeFrame", [&] { return packFrame(input, wire).value; });
    measure("decode",
            [&] { return unpackBody(cobs::Input(wire).first(wire.size() - 1), decoded).value; });
    measure("feed", [&] { return receive(rx, wire).payload.size(); });
}
