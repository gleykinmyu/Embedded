#pragma once
#include <io/stream.hpp>
#include <string_view>
// Host only. Calls are serialized. The fake controller returns the submission ticket.
struct CdcStream final : io::IByteStream {
    using Result = io::Result<std::size_t>;
    using Status = io::Status;
    std::uint8_t packet[64], slot[8];
    std::size_t head{}, end{}, used{}, capacity = 8;
    std::uint64_t ticket{};
    unsigned cancelled{}, late{};
    bool online = true, stall{}, zero{};
    void disconnect() noexcept {
        online = false;
        head = end = 0;
        if (used)
            ++cancelled;
        used = 0; // synchronous controller fence in the model
    }
    bool receive(std::string_view s) noexcept {
        if (!online || head != end || s.size() > sizeof packet)
            return false;
        head = 0;
        end = s.size();
        for (size_t i = 0; i < end; ++i)
            packet[i] = s[i];
        return true;
    }
    Result read(io::Bytes b) noexcept override {
        if (!online)
            return {Status::NotOpen, 0};
        auto n = std::min(b.size(), end - head);
        std::copy_n(packet + head, n, b.begin());
        head += n;
        return {n || b.empty() ? Status::Ok : Status::WouldBlock, n};
    }
    Result write(io::ConstBytes b) noexcept override {
        if (!online)
            return {Status::NotOpen, 0};
        if (b.empty() || zero)
            return {Status::Ok, 0};
        if (used || stall)
            return {Status::WouldBlock, 0};
        used = std::min({b.size(), capacity, sizeof slot});
        std::copy_n(b.begin(), used, slot);
        ++ticket;
        return {used == b.size() ? Status::Ok : Status::WouldBlock, used};
    }
    Status sync() noexcept override {
        return !online ? Status::NotOpen : used ? Status::WouldBlock : Status::Ok;
    }
    template<class Sink>
    void complete(std::uint64_t id, Sink& wire) {
        if (!online || !used || id != ticket) {
            ++late;
            return;
        }
        wire.append(reinterpret_cast<const char*>(slot), used);
        used = 0;
    }
};
