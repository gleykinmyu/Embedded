#pragma once
#include "block.hpp"

namespace w25q16 {
// Single owner, foreground only. Copy writes before returning, borrow reads
// through completion. Continue polling on USB reset to finish sector repair.
class Async {
    using S = io::Status;
    static constexpr unsigned sector = Flash::sectorSize, page = Flash::pageSize, chunk = 512;
    enum class Phase { Ready, Read, Load, Erase, Program, Wait, Verify };
    Partition& disk;
    Flash& flash;
    static_assert(sector / page == 16);
    uint8_t staging[sector];
    io::Bytes output{};
    timing::Timeout timer;
    uint32_t address{};
    unsigned size{}, done{}, pos{}, changed{};
    Phase phase{};
    bool writing{}, discard{};

    S step() noexcept {
        const auto addr = address + done;
        const auto base = addr - addr % sector;
        auto* buf = disk.buf;
        S s;
        switch (phase) {
        case Phase::Ready:
            s = flash.ready(timer, false);
            if (s != S::Ok)
                return s;
            phase = writing ? Phase::Load : Phase::Read;
            break;
        case Phase::Read:
            if (discard)
                return S::Ok;
            s = flash.readData(timer, addr, output.subspan(done, chunk));
            if (s != S::Ok)
                return s;
            done += chunk;
            if (done == size)
                return S::Ok;
            break;
        case Phase::Load: {
            s = flash.readData(timer, base + pos, {buf + pos, chunk});
            if (s != S::Ok)
                return s;
            pos += chunk;
            if (pos < sector)
                break;
            pos = 0;
            const auto offset = addr % sector;
            const auto n = std::min<unsigned>(size - done, sector - offset);
            changed = 0;
            bool erase = false;
            for (unsigned i = 0; i < n; ++i) {
                auto& old = buf[offset + i];
                const auto value = staging[done + i];
                if (old == value)
                    continue;
                erase |= (old & value) != value;
                changed |= 1u << ((offset + i) / page);
                old = value;
            }
            phase = erase ? Phase::Erase : Phase::Program;
            break;
        }
        case Phase::Erase:
            s = flash.issueErase(timer, base);
            if (s != S::Ok)
                return s;
            changed = 0xffff;
            phase = Phase::Wait;
            break;
        case Phase::Wait:
            s = flash.ready(timer, true);
            if (s != S::Ok)
                return s;
            phase = Phase::Program;
            break;
        case Phase::Program:
            while (pos < sector) {
                auto i = pos;
                pos += page;
                if (!(changed & (1u << (i / page))) ||
                    std::all_of(buf + i, buf + i + page, [](auto b) { return b == 255; }))
                    continue;
                s = flash.issueProgram(timer, base + i, {buf + i, page});
                if (s != S::Ok)
                    return s;
                phase = Phase::Wait;
                return S::WouldBlock;
            }
            pos = 0;
            phase = Phase::Verify;
            break;
        case Phase::Verify: {
            uint8_t check[chunk];
            s = flash.readData(timer, base + pos, check);
            if (s != S::Ok)
                return s;
            if (std::memcmp(buf + pos, check, chunk))
                return S::DataError;
            pos += chunk;
            if (pos == sector) {
                done += std::min<unsigned>(size - done, sector - addr % sector);
                if (done == size)
                    return S::Ok;
                pos = 0;
                phase = Phase::Load;
            }
            break;
        }
        }
        return S::WouldBlock;
    }

public:
    explicit Async(Partition& p) : disk(p), flash(p.flash) {}
    Async(const Async&) = delete;
    S begin(bool write, uint32_t first, io::Bytes data, misc::Millis ms) noexcept {
        auto result = disk.check(first, data.size(), ms);
        if (result != S::Ok)
            return result;
        if (data.size() > sector)
            return S::InvalidArgument;
        if (!ms)
            return S::Timeout;
        address = disk.base + first * 512;
        size = data.size();
        done = pos = 0;
        writing = write;
        discard = false;
        if (write)
            std::memcpy(staging, data.data(), size);
        else
            output = data;
        timer.start(disk.now(), ms);
        phase = Phase::Ready;
        disk.pending = this;
        return S::Ok;
    }
    bool waiting() const noexcept { return phase == Phase::Wait; }
    S poll(bool cancel = false) noexcept {
        if (disk.pending != this)
            return S::NotReady;
        discard |= cancel;
        const auto s = step();
        if (s != S::WouldBlock) {
            disk.pending = nullptr;
            output = {};
            if (s != S::Ok)
                disk.current = io::block::State::Fault;
        }
        return s;
    }
};
}
