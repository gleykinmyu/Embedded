#pragma once
#include <stm32f4/usb_composite.hpp>
#include <algorithm>
#include <cstring>

namespace stm32f4 {
// Borrow three ready, distinct 512-byte devices and a monotonic millisecond clock.
// The SD must have one FAT32 MBR partition. Flash and RAM contain raw FAT12 volumes.
// Drain backend() before invalidating the map or releasing any borrowed objects.
// One MSC queue. Keep the physical SD partition in place and append
// two virtual partitions. Never forward writes to partition metadata.
class UsbPartitionMap final : public io::block::IBlockDevice {
    using S = io::Status;
    using State = io::block::State;
    using Async = stm32f4::UsbComposite::Async;
    struct Region {
        IBlockDevice& disk;
        Async async;
        uint32_t start{}, size{}, offset{};
    } parts[3];
    uint8_t mbr[512]{};
    State state_ = State::Uninitialized;
    uint32_t blocks{};
    uint32_t signature;
    uint32_t (*now)();
    enum class Job { Idle, Immediate, External };
    Job job{};
    Async active{};
    static uint32_t get(const uint8_t* p) {
        return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }
    static void put(uint8_t* p, uint32_t v) {
        for (unsigned i = 0; i < 4; ++i)
            p[i] = uint8_t(v >> (8 * i));
    }
    S validate(uint32_t a, size_t bytes) const {
        if (state_ != State::Ready)
            return S::NotReady;
        if (job != Job::Idle)
            return S::WouldBlock;
        if (!bytes || bytes % 512)
            return S::InvalidArgument;
        return a < blocks && bytes / 512 <= blocks - a ? S::Ok : S::OutOfRange;
    }
    Region* locate(uint32_t a, size_t count) {
        for (auto& r : parts)
            if (a >= r.start && a - r.start < r.size && count <= r.size - (a - r.start))
                return &r;
        return nullptr;
    }
    S begin(bool write, uint32_t a, io::Bytes data) {
        auto s = validate(a, data.size());
        if (s != S::Ok)
            return s;
        auto* r = locate(a, data.size() / 512);
        if (r && r->async.begin) {
            active = r->async;
            s = active.begin(active.context, write, a - r->start + r->offset, data);
            if (s == S::Ok)
                job = Job::External;
        } else {
            s = write ? this->write(a, data, 500) : read(a, data, 500);
            if (s == S::Ok)
                job = Job::Immediate;
        }
        return s;
    }
    S poll(bool discard) {
        if (job == Job::Idle)
            return S::NotReady;
        auto s = job == Job::Immediate ? S::Ok : active.poll(active.context, discard);
        if (s != S::WouldBlock)
            job = Job::Idle;
        return s;
    }

public:
    UsbPartitionMap(IBlockDevice& sd, Async sdBackend, IBlockDevice& flash, Async flashBackend,
                    IBlockDevice& ram, uint32_t id, uint32_t (*clockMs)()) noexcept
        : parts{{sd, sdBackend}, {flash, flashBackend}, {ram, {}}}, signature(id), now(clockMs) {}
    UsbPartitionMap(const UsbPartitionMap&) = delete;
    UsbPartitionMap& operator=(const UsbPartitionMap&) = delete;
    [[nodiscard]] Async backend() noexcept {
        return {this,
                [](void* c, bool w, uint32_t a, io::Bytes b) noexcept {
                    return static_cast<UsbPartitionMap*>(c)->begin(w, a, b);
                },
                [](void* c, bool discard) noexcept {
                    return static_cast<UsbPartitionMap*>(c)->poll(discard);
                }};
    }
    State state() const noexcept override { return state_; }
    io::Result<io::block::Layout> layout() const noexcept override {
        return {state_ == State::Ready ? S::Ok : S::NotReady, {512, blocks}};
    }
    void deinitialize() noexcept override { state_ = State::Uninitialized; }
    S initialize(misc::Millis ms) noexcept override {
        if (job != Job::Idle)
            return S::WouldBlock;
        state_ = State::Uninitialized;
        if (!now || ms > kMaxTimeout || &parts[0].disk == &parts[1].disk ||
            &parts[0].disk == &parts[2].disk || &parts[1].disk == &parts[2].disk)
            return S::InvalidArgument;
        for (auto& r : parts) {
            auto l = r.disk.layout();
            if (!l || r.disk.state() != State::Ready)
                return S::NotReady;
            if (l.value.blockSize != 512 || !l.value.blockCount ||
                bool(r.async.begin) != bool(r.async.poll))
                return S::InvalidArgument;
            r.size = l.value.blockCount;
        }
        auto s = parts[0].disk.read(0, mbr, ms);
        if (s != S::Ok)
            return s;
        auto p = mbr + 446;
        if (mbr[510] != 85 || mbr[511] != 170 || (p[4] != 0x0c && p[4] != 0x0b) || !get(p + 8) ||
            !get(p + 12) || get(p + 8) >= parts[0].size || get(p + 12) > parts[0].size - get(p + 8))
            return S::Unsupported;
        for (unsigned i = 1; i < 4; ++i)
            if (p[16 * i + 4])
                return S::Unsupported;
        // Windows otherwise tries WRITE(10) at LBA 0 to assign a disk ID.
        put(mbr + 440, signature ? signature : 1u);
        uint64_t end = parts[0].size;
        parts[0].start = parts[0].offset = get(p + 8);
        parts[0].size = get(p + 12);
        for (unsigned i = 1; i < 3; ++i) {
            auto& r = parts[i];
            end = (end + 2047) & ~uint64_t(2047);
            if (end + r.size > UINT32_MAX)
                return S::OutOfRange;
            r.start = uint32_t(end);
            end += r.size;
            p += 16;
            memset(p, 0, 16);
            p[4] = 1;
            p[1] = p[5] = 254;
            p[2] = p[3] = p[6] = p[7] = 255;
            put(p + 8, r.start);
            put(p + 12, r.size);
        }
        blocks = uint32_t(end);
        state_ = State::Ready;
        return S::Ok;
    }
    S read(uint32_t a, io::Bytes out, misc::Millis ms) noexcept override {
        if (ms > kMaxTimeout)
            return S::InvalidArgument;
        auto s = validate(a, out.size());
        if (s != S::Ok)
            return s;
        timing::Timeout budget(now(), ms);
        // Discovery may read the virtual table and adjacent padding together.
        while (!out.empty()) {
            auto* r = locate(a, 1);
            if (r) {
                auto n = std::min<size_t>(out.size() / 512, r->size - (a - r->start));
                s = r->disk.read(a - r->start + r->offset, out.first(n * 512),
                                 budget.remaining(now()));
                if (s != S::Ok)
                    return s;
                a += n;
                out = out.subspan(n * 512);
            } else {
                if (!a)
                    memcpy(out.data(), mbr, 512);
                else
                    memset(out.data(), 0, 512);
                ++a;
                out = out.subspan(512);
            }
        }
        return S::Ok;
    }
    S write(uint32_t a, io::ConstBytes in, misc::Millis ms) noexcept override {
        if (ms > kMaxTimeout)
            return S::InvalidArgument;
        auto s = validate(a, in.size());
        if (s != S::Ok)
            return s;
        auto* r = locate(a, in.size() / 512);
        return r ? r->disk.write(a - r->start + r->offset, in, ms) : S::AccessDenied;
    }
    S sync(misc::Millis ms) noexcept override {
        if (job != Job::Idle)
            return S::WouldBlock;
        // Re-export flushes the underlying volumes before re-reading the MBR,
        // including after a failed attempt to rebuild the map.
        if (!now || ms > kMaxTimeout)
            return S::InvalidArgument;
        timing::Timeout budget(now(), ms);
        for (auto& r : parts) {
            auto s = r.disk.sync(budget.remaining(now()));
            if (s != S::Ok)
                return s;
        }
        return S::Ok;
    }
};
}
