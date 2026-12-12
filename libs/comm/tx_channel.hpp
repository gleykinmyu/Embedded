#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "mem/list.hpp"
#include "ms_timer.hpp"

namespace comm {

/** Один приоритет на очередь узла и поле приоритета среды. Max выигрывает (R11). */
enum class Priority : uint8_t {
    Max = 0,
    High = 1,
    Mid = 2,
    Low = 3,
};

inline constexpr uint8_t kPriorityLevels = 4;

/** Итог одного кадра в сервисе датаграмм. Sent — отдан в среду, не доставлен (R12). */
enum class TxResult : uint8_t {
    Sent,
    NotSent,
};

class TxChannel : private mem::ListNode {
    friend class TxScheduler;
    friend class mem::List<TxChannel>;
#ifndef NDEBUG
    uint16_t _outstanding = 0;
#endif
    Priority _queued = Priority::Low;

public:
    TxChannel() = default;
    TxChannel(const TxChannel&) = delete;
    TxChannel& operator=(const TxChannel&) = delete;
    bool queued() const noexcept { return linked(); }
    void cancel() noexcept { unlink(); }

protected:
    ~TxChannel() { assert(_outstanding == 0); }
    virtual void onWrite(MISC::time_t) {}
    virtual void onDone(uintptr_t, TxResult) {}
};

struct TxToken {
    TxChannel* channel = nullptr;
    uintptr_t id = 0;
};

#if UINTPTR_MAX == UINT32_MAX
static_assert(sizeof(TxChannel) <= 16);
static_assert(sizeof(TxToken) == 8);
#endif

class TxScheduler {
public:
    void require(TxChannel& ch, Priority priority) noexcept
    {
        const auto index = static_cast<uint8_t>(priority);
        assert(index < kPriorityLevels);
        if (ch.queued() && ch._queued == priority) {
            return;
        }
        ch.cancel();
        ch._queued = priority;
        _levels[index].pushBack(ch);
    }

    Priority priority() const noexcept { return _priority; }

    bool idle() const noexcept
    {
        if (_current || _inFlight) return false;
        for (const auto& queue : _levels) {
            if (!queue.empty()) return false;
        }
        return true;
    }

protected:
    bool serveNext(MISC::time_t now) noexcept
    {
        for (auto& queue : _levels) {
            if (auto* ch = queue.popFront()) {
                _current = ch;
                _consumed = false;
                _priority = ch->_queued;
                ch->onWrite(now);
                _current = nullptr;
                return true;
            }
        }
        return false;
    }

    bool consume(TxToken token) noexcept
    {
        if (!_current || _consumed || token.channel != _current) return false;
        // Consume before calling the driver, including on refusal.
        _consumed = true;
        return true;
    }

    void acceptedTx([[maybe_unused]] TxToken token) noexcept
    {
        ++_inFlight;
#ifndef NDEBUG
        ++token.channel->_outstanding;
#endif
    }

    void completeTx(TxToken token, TxResult result) noexcept
    {
        assert(token.channel && _inFlight);
        --_inFlight;
#ifndef NDEBUG
        assert(token.channel->_outstanding);
        --token.channel->_outstanding;
#endif
        token.channel->onDone(token.id, result);
    }

    std::size_t _inFlight = 0;

private:
    mem::List<TxChannel> _levels[kPriorityLevels];
    TxChannel* _current = nullptr;
    bool _consumed = false;
    Priority _priority = Priority::Low;
};

} // namespace comm
