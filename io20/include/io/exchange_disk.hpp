#pragma once
#include <io/block.hpp>
#include <cstring>

namespace io::block {
// Volatile LBA map over pre-erased, memory-mapped staging slots.
// Metadata stays in RAM. A replacement becomes visible only after verification.
template<class Store, unsigned Blocks = 192, unsigned Metadata = 7>
class ExchangeDisk final : public IBlockDevice {
    static_assert(Blocks > Metadata && Store::slots <= 255);
    Store store{};
    uint8_t metadata[Metadata][512]{};
    uint8_t map[Blocks - Metadata]{};
    unsigned used{};
    State current = State::Uninitialized;
    Status check(Address a, size_t n) const {
        if (current != State::Ready)
            return Status::NotReady;
        if (n % 512)
            return Status::InvalidArgument;
        return a > Blocks || n / 512 > Blocks - a ? Status::OutOfRange : Status::Ok;
    }

public:
    State state() const noexcept override { return current; }
    Result<Layout> layout() const noexcept override { return {check(0, 0), {512, Blocks}}; }
    Status initialize(misc::Millis ms) noexcept override {
        if (current == State::Ready)
            return Status::Ok;
        if (!store.prepare(ms))
            return Status::IoError;
        memset(metadata, 0, sizeof metadata);
        memset(map, 0, sizeof map);
        used = 0;
        current = State::Ready;
        return Status::Ok;
    }
    void deinitialize() noexcept override { current = State::Uninitialized; }
    Status sync(misc::Millis) noexcept override { return check(0, 0); }
    const uint8_t* sector(Address a) const {
        if (a >= Blocks)
            return nullptr;
        if (a < Metadata)
            return metadata[a];
        auto entry = map[a - Metadata];
        return entry ? store.at(entry - 1) : nullptr;
    }
    Status read(Address a, Bytes out, misc::Millis) noexcept override {
        auto status = check(a, out.size());
        if (status != Status::Ok)
            return status;
        while (!out.empty()) {
            auto p = sector(a++);
            if (p)
                memcpy(out.data(), p, 512);
            else
                memset(out.data(), 0, 512);
            out = out.subspan(512);
        }
        return Status::Ok;
    }
    Status write(Address a, ConstBytes in, misc::Millis timeout) noexcept override {
        auto status = check(a, in.size());
        if (status != Status::Ok)
            return status;
        auto started = store.now();
        while (!in.empty()) {
            if (a < Metadata)
                memcpy(metadata[a], in.data(), 512);
            else if (!sector(a) || memcmp(sector(a), in.data(), 512)) {
                if (used == Store::slots)
                    return Status::NoSpace;
                if (store.now() - started >= timeout)
                    return Status::Timeout;
                auto index = used++;
                if (!store.put(index, in.first(512)) || memcmp(store.at(index), in.data(), 512))
                    return Status::IoError;
                map[a - Metadata] = uint8_t(index + 1);
            }
            ++a;
            in = in.subspan(512);
        }
        return Status::Ok;
    }
};
}
