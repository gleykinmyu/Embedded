#include <w25q16/block.hpp>
#include <w25q16/w25q16.hpp>
#include <algorithm>
#include <array>
#include <cstdlib>

namespace {
using Byte = std::uint8_t;
using io::Status;
using w25q16::Flash;
misc::Millis tick;
unsigned delays;
bool selected;
misc::Millis now() noexcept {
    return tick;
}
void delay(misc::Millis ms) noexcept {
    if (selected || !ms)
        std::abort();
    tick += ms;
    ++delays;
}

struct Model final : io::ISpiDevice {
    std::array<Byte, Flash::sectorSize> sector{};
    bool wrongId{}, locked{}, wel{}, drop{}, fail{}, stuck{};
    unsigned polls{}, operations{}, programs{}, erases{};
    bool protocolError{};
    Status doTransfer(Segments parts, misc::Millis ms) noexcept override {
        if (!ms || selected || !parts[0].isWrite())
            return Status::InvalidArgument;
        selected = true;
        struct Release {
            ~Release() { selected = false; }
        } release;
        ++operations;
        ++tick;
        if (fail)
            return Status::IoError;
        auto cmd = parts.front().tx();
        auto op = cmd.front();
        if (op == 5) {
            if (parts.size() != 2 || parts[1].rx().size() != 1)
                return Status::InvalidArgument;
            parts[1].rx()[0] = Byte((stuck || polls ? 1 : 0) | (wel ? 2 : 0));
            if (polls)
                --polls;
            return Status::Ok;
        }
        if (polls || stuck) {
            protocolError = true;
            return Status::IoError;
        }
        if (op == 0x9f) {
            if (parts.size() != 2 || parts[1].rx().size() != 3)
                return Status::InvalidArgument;
            auto id = parts[1].rx();
            id[0] = 0xef;
            id[1] = 0x40;
            id[2] = wrongId ? 0x16 : 0x15;
            return Status::Ok;
        }
        if (op == 6 && parts.size() == 1) {
            wel = !locked;
            return Status::Ok;
        }
        if (cmd.size() != 4)
            return Status::InvalidArgument;
        std::uint32_t addr = (cmd[1] << 16) | (cmd[2] << 8) | cmd[3];
        if (addr < Flash::capacity - Flash::sectorSize || addr >= Flash::capacity)
            return Status::OutOfRange;
        auto pos = addr % Flash::sectorSize;
        if (op == 3 && parts.size() == 2 && parts[1].isRead()) {
            if (parts[1].size() > sector.size() - pos)
                return Status::OutOfRange;
            std::copy_n(sector.data() + pos, parts[1].size(), parts[1].rx().data());
            return Status::Ok;
        }
        if (!wel)
            return Status::AccessDenied;
        wel = false;
        polls = 2;
        if (op == 0x20 && parts.size() == 1 && !pos) {
            ++erases;
            if (!drop)
                sector.fill(0xff);
        } else if (op == 2 && parts.size() == 2 && parts[1].isWrite()) {
            if (parts[1].size() > Flash::pageSize - pos % Flash::pageSize)
                return Status::OutOfRange;
            ++programs;
            if (!drop)
                for (auto b : parts[1].tx())
                    sector[pos++] &= b;
        } else
            return Status::Unsupported;
        return Status::Ok;
    }
};
}
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            return __LINE__;                                                                       \
    } while (false)
int main() {
    Model model;
    Flash flash(model, {now, delay});
    constexpr auto base = Flash::capacity - Flash::sectorSize;
    std::array<Byte, 256> page{};
    page.fill(0x5a);
    CHECK(flash.programPage(base, page, 100) == Status::NotReady);
    CHECK(flash.probe(0) == Status::Timeout && !model.operations);
    CHECK(flash.probe(UINT32_MAX) == Status::InvalidArgument);
    constexpr auto maxMs = io::ITransfer::kMaxTimeout;
    CHECK(flash.probe(maxMs + 1) == Status::InvalidArgument && !model.operations);
    tick = UINT32_MAX - maxMs + 1; // The first deadline lands exactly on tick zero.
    CHECK(flash.probe(maxMs) == Status::Ok);
    model.wrongId = true;
    CHECK(flash.probe(50) == Status::Unsupported);
    CHECK(flash.eraseSector(base, 100) == Status::NotReady);
    model.wrongId = false;
    CHECK(flash.probe(50) == Status::Ok);
    auto calls = model.operations;
    CHECK(flash.read(UINT32_MAX, page, 1) == Status::OutOfRange);
    CHECK(flash.programPage(base + 1, page, 25) == Status::OutOfRange);
    CHECK(flash.eraseSector(base + 1, 25) == Status::InvalidArgument);
    CHECK(flash.eraseSector(base, 0) == Status::Timeout && model.operations == calls);
    model.locked = true;
    CHECK(flash.eraseSector(base, 50) == Status::AccessDenied && !model.erases);
    model.locked = false;
    tick = UINT32_MAX - 7;
    CHECK(flash.eraseSector(base, 150) == Status::Ok && delays == 2);
    const auto address = Flash::capacity - Flash::pageSize;
    CHECK(flash.programPage(address, page, 50) == Status::Ok);
    std::array<Byte, 256> dst{};
    CHECK(flash.read(address, dst, 20) == Status::Ok && dst == page);
    CHECK(flash.probe(0) == Status::Timeout);
    CHECK(flash.read(address, dst, 20) == Status::NotReady);
    CHECK(flash.probe(20) == Status::Ok);
    model.drop = true;
    CHECK(flash.eraseSector(base, 150) == Status::DataError);
    page.fill(0x00);
    CHECK(flash.programPage(address, page, 50) == Status::DataError);
    model.drop = false;
    CHECK(flash.eraseSector(base, 6) == Status::Timeout && model.polls == 1);
    CHECK(flash.read(address, dst, 20) == Status::Ok && dst.front() == 0xff);
    CHECK(model.erases == 3 && !model.protocolError);
    model.stuck = true;
    auto start = tick;
    CHECK(flash.programPage(address, page, 5) == Status::Timeout && tick - start == 5);
    CHECK(model.programs == 2);
    model.stuck = false;
    model.fail = true;
    CHECK(flash.read(address, dst, 20) == Status::IoError && !selected);
    model.fail = false;
    w25q16::Partition bad(flash, base + 512, 4096, now), disk(flash, base, 4096, now);
    CHECK(bad.initialize(50) == Status::InvalidArgument);
    CHECK(disk.initialize(50) == Status::Ok);
    std::array<Byte, 512> a{}, b{};
    CHECK(disk.write(8, a, 500) == Status::OutOfRange);
    CHECK(disk.write(1, a, 500) == Status::Ok);
    CHECK(disk.write(0, a, 500) == Status::Ok);
    auto programs = model.programs;
    CHECK(disk.write(0, a, 500) == Status::Ok && programs == model.programs);
    a.fill(255);
    CHECK(disk.write(0, a, 500) == Status::Ok);
    CHECK(disk.read(0, b, 50) == Status::Ok && b == a);
    a.fill(0);
    CHECK(disk.read(1, b, 50) == Status::Ok && b == a);
    return 0;
}
