#include <w25q16/w25q16.hpp>
#include <algorithm>
#include <array>
#include <cstdio>

namespace {
misc::Millis tick = UINT32_MAX - 1;
misc::Millis now() noexcept {
    return tick;
}
void delay(misc::Millis ms) noexcept {
    tick += ms;
}

// Read-only model for this example. One transfer represents one CS assertion.
class FlashModel final : public io::ISpiDevice {
    static constexpr std::array<std::uint8_t, 3> id{0xef, 0x40, 0x15};
    static constexpr std::array<std::uint8_t, 4> header{'D', 'A', 'T', 'A'};

    io::Status doTransfer(Segments parts, misc::Millis timeoutMs) noexcept override {
        if (!timeoutMs)
            return io::Status::Timeout;
        if (parts.size() != 2 || !parts[0].isWrite() || !parts[1].isRead())
            return io::Status::Unsupported;

        const auto command = parts[0].tx();
        auto reply = parts[1].rx();
        ++tick;
        if (command.size() == 1 && command[0] == 0x05 && reply.size() == 1)
            reply[0] = 0; // Ready.
        else if (command.size() == 1 && command[0] == 0x9f && reply.size() == id.size())
            std::copy(id.begin(), id.end(), reply.begin());
        else if (command.size() == 4 && command[0] == 0x03 && command[1] == 0 && command[2] == 0 &&
                 command[3] == 0 && reply.size() == header.size())
            std::copy(header.begin(), header.end(), reply.begin());
        else
            return io::Status::Unsupported;
        return io::Status::Ok;
    }
};
} // namespace

int main() {
    FlashModel spi;
    w25q16::Flash flash{spi, {now, delay}};
    if (flash.probe(100) != io::Status::Ok)
        return 1;

    std::array<std::uint8_t, 4> bytes{};
    if (flash.read(0, bytes, 50) != io::Status::Ok)
        return 2;
    if (bytes != std::array<std::uint8_t, 4>{'D', 'A', 'T', 'A'})
        return 3;
    for (auto byte : bytes)
        std::putchar(byte);
    std::putchar('\n');
}
