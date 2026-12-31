#pragma once
#include "w25q16.hpp"
#include <io/block.hpp>
#include <algorithm>
#include <cstring>

namespace w25q16 {
// A sector-aligned partition. Synchronous writes, no wear levelling or power-loss protection.
class Partition final : public io::block::IBlockDevice {
    friend class Async;
    class Async* pending{};
    using Status = io::Status;
    using State = io::block::State;
    using Ms = misc::Millis;
    static constexpr unsigned sector = Flash::sectorSize, page = Flash::pageSize;
    Flash& flash;
    uint32_t base, length;
    Ms (*now)();
    State current = State::Uninitialized;
    uint8_t buf[sector];
    Status check(uint32_t first, size_t size, Ms ms) const {
        if (pending)
            return Status::WouldBlock;
        if (current != State::Ready)
            return Status::NotReady;
        if (!size || size % 512 || ms > kMaxTimeout)
            return Status::InvalidArgument;
        return first < length / 512 && size <= length - first * 512 ? Status::Ok
                                                                    : Status::OutOfRange;
    }
    Status patch(uint32_t addr, unsigned off, io::ConstBytes data, timing::Timeout timer) {
        auto s = flash.read(addr, buf, timer.remaining(now()));
        if (s != Status::Ok)
            return s;
        bool changed[sector / page]{}, erase = false;
        for (unsigned i = 0; i < data.size(); ++i) {
            auto& old = buf[off + i];
            if (old == data[i])
                continue;
            changed[(off + i) / page] = true;
            if ((old & data[i]) != data[i])
                erase = true;
            old = data[i];
        }
        if (erase) {
            s = flash.eraseSector(addr, timer.remaining(now()));
            if (s != Status::Ok)
                return s;
        }
        for (unsigned i = 0; i < sector; i += page) {
            if (!erase && !changed[i / page])
                continue;
            if (std::all_of(buf + i, buf + i + page, [](auto b) { return b == 255; }))
                continue;
            s = flash.programPage(addr + i, {buf + i, page}, timer.remaining(now()));
            if (s != Status::Ok)
                return s;
        }
        return Status::Ok;
    }

public:
    Partition(Flash& f, uint32_t offset, uint32_t bytes, Ms (*clock)())
        : flash(f), base(offset), length(bytes), now(clock) {}
    State state() const noexcept override { return current; }
    Status initialize(Ms ms) noexcept override {
        if (pending)
            return Status::WouldBlock;
        if (!now || !length || base % sector || length % sector || base > Flash::capacity ||
            length > Flash::capacity - base || ms > kMaxTimeout)
            return Status::InvalidArgument;
        auto s = flash.probe(ms);
        current = s == Status::Ok ? State::Ready : State::Fault;
        return s;
    }
    void deinitialize() noexcept override { current = State::Uninitialized; }
    io::Result<io::block::Layout> layout() const noexcept override {
        return {current == State::Ready ? Status::Ok : Status::NotReady, {512, length / 512}};
    }
    Status read(uint32_t first, io::Bytes out, Ms ms) noexcept override {
        auto s = check(first, out.size(), ms);
        return s == Status::Ok ? flash.read(base + first * 512, out, ms) : s;
    }
    Status write(uint32_t first, io::ConstBytes in, Ms ms) noexcept override {
        auto s = check(first, in.size(), ms);
        if (s != Status::Ok)
            return s;
        timing::Timeout timer(now(), ms);
        auto addr = base + first * 512;
        while (!in.empty()) {
            auto off = addr % sector;
            auto n = std::min<size_t>(sector - off, in.size());
            s = patch(addr - off, off, in.first(n), timer);
            if (s != Status::Ok)
                return s;
            addr += n;
            in = in.subspan(n);
        }
        return Status::Ok;
    }
    Status sync(Ms ms) noexcept override { return check(0, 512, ms); }
};
}
