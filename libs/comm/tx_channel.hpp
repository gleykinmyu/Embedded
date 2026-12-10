/**
 * @file comm/tx_channel.hpp
 * @brief comm::TxChannel / TxGrant / TxQueue — намерение передать и очередь поставщика.
 *
 * Канал принадлежит отправителю своего PDU (ARCHITECTURE.md, R9, R21).
 * Запрос повторяемый и не может не удаться:
 *   Idle   → Queued, в конец своего уровня приоритета;
 *   Queued → ничего, запросы склеиваются;
 *   Active / Done → отметка повтора: после доставки итога канал встаёт в очередь сам.
 *
 * Поставщик слотов (транспорт, терминирующий слой) — наследник TxQueue.
 * serveNext берёт канал высшего уровня и вызывает Write(TxGrant&) владельца.
 * Владелец либо один раз вызывает send своего порта, либо ничего не вызывает.
 * Второе значит «нечего отправлять»: канал возвращается в Idle без Done.
 * Разрешение действует только внутри Write (R27).
 *
 * Итог кадра (Sent / NotSent) поставщик фиксирует finish, а доставляет deliver
 * из своего tick. Done не вызывается из request, cancel, serveNext и finish.
 *
 * Внутри уровня порядок круговой: канал после итога встаёт в конец уровня.
 * Уничтожение канала в Active — нарушение контракта: поставщик держит указатель.
 * В остальных состояниях узел снимается деструктором.
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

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

class TxChannel;
class TxQueue;

/** Право на одну запись кадра. Живёт на стеке поставщика на время Write. */
class TxGrant {
public:
    TxGrant(const TxGrant&) = delete;
    TxGrant& operator=(const TxGrant&) = delete;

    [[nodiscard]] Priority priority() const noexcept;

    /** Время tick поставщика, выдавшего разрешение (R19). */
    [[nodiscard]] MISC::time_t now() const noexcept { return _now; }

    /** send по этому разрешению уже вызван. */
    [[nodiscard]] bool used() const noexcept { return _used; }

private:
    friend class TxQueue;

    TxGrant(TxChannel& channel, MISC::time_t now) noexcept
        : _channel(channel)
        , _now(now)
    {}

    TxChannel& _channel;
    MISC::time_t _now;
    bool _used = false;
    bool _ok = true;
};

class TxChannel : private mem::ListNode {
public:
    enum class State : uint8_t {
        Idle,   ///< свободен
        Queued, ///< ждёт слота
        Active, ///< идёт запись или кадр у поставщика
        Done,   ///< итог ждёт доставки из tick
    };

    TxChannel() noexcept = default;
    TxChannel(const TxChannel&) = delete;
    TxChannel& operator=(const TxChannel&) = delete;

    ~TxChannel() { assert(_state != State::Active); }

    /**
     * Привязать к методам владельца. Только в Idle, обычно в конструкторе владельца.
     * Done можно не задавать: итог кадра владельцу не нужен.
     */
    template <class O, void (O::*Write)(TxGrant&), void (O::*Done)(TxResult) = nullptr>
    void bind(O& owner, Priority prio) noexcept
    {
        assert(_state == State::Idle);
        assert(static_cast<uint8_t>(prio) < kPriorityLevels);
        _owner = &owner;
        _write = &writeThunk<O, Write>;
        if constexpr (Done != nullptr) {
            _done = &doneThunk<O, Done>;
        } else {
            _done = nullptr;
        }
        _prio = prio;
    }

    [[nodiscard]] State state() const noexcept { return _state; }
    [[nodiscard]] Priority priority() const noexcept { return _prio; }
    [[nodiscard]] bool isIdle() const noexcept { return _state == State::Idle; }
    [[nodiscard]] bool bound() const noexcept { return _write != nullptr; }

    /** Повтор после текущего итога уже запрошен. */
    [[nodiscard]] bool repeatPending() const noexcept { return _again; }

private:
    friend class TxQueue;
    friend class TxGrant;
    friend class mem::List<TxChannel>;

    template <class O, void (O::*W)(TxGrant&)>
    static void writeThunk(void* owner, TxGrant& grant)
    {
        (static_cast<O*>(owner)->*W)(grant);
    }

    template <class O, void (O::*D)(TxResult)>
    static void doneThunk(void* owner, TxResult result)
    {
        (static_cast<O*>(owner)->*D)(result);
    }

    void* _owner = nullptr;
    void (*_write)(void*, TxGrant&) = nullptr;
    void (*_done)(void*, TxResult) = nullptr;
    State _state = State::Idle;
    Priority _prio = Priority::Low;
    TxResult _result = TxResult::NotSent;
    bool _again = false;
};

inline Priority TxGrant::priority() const noexcept { return _channel._prio; }

/**
 * Очередь каналов поставщика: по списку на уровень приоритета и список итогов.
 * request и cancel публичны: их вызывает порт этого поставщика.
 */
class TxQueue {
public:
    TxQueue() = default;
    TxQueue(const TxQueue&) = delete;
    TxQueue& operator=(const TxQueue&) = delete;

    void request(TxChannel& ch) noexcept
    {
        assert(ch.bound());
        switch (ch._state) {
        case TxChannel::State::Idle:
            enqueue(ch);
            break;
        case TxChannel::State::Queued:
            break;
        case TxChannel::State::Active:
        case TxChannel::State::Done:
            ch._again = true;
            break;
        }
    }

    /** Снять Queued и отложенный повтор. Кадр в Active не отзывается; Done не вызывается. */
    void cancel(TxChannel& ch) noexcept
    {
        ch._again = false;
        if (ch._state == TxChannel::State::Queued) {
            ch.unlink();
            ch._state = TxChannel::State::Idle;
        }
    }

    /** Нет каналов в очереди и у поставщика. Ждущие доставки итоги не считаются. */
    [[nodiscard]] bool idle() const noexcept { return _inFlight == 0u && !hasQueued(); }

    [[nodiscard]] bool hasQueued() const noexcept
    {
        for (const auto& level : _levels) {
            if (!level.empty()) {
                return true;
            }
        }
        return false;
    }

protected:
    enum class Served : uint8_t {
        Empty,    ///< очередь пуста
        Declined, ///< владелец ничего не отправил
        Failed,   ///< кадр не принят, итог NotSent ждёт deliver
        Taken,    ///< кадр у поставщика, итог придёт через finish
    };

    ~TxQueue() = default;

    /** Следующий канал → Write. Повторный вход из Write запрещён. */
    Served serveNext(MISC::time_t now) noexcept
    {
        TxChannel* ch = popNext();
        if (ch == nullptr) {
            return Served::Empty;
        }
        ch->_state = TxChannel::State::Active;
        TxGrant grant(*ch, now);
        assert(_grant == nullptr);
        _grant = &grant;
        ch->_write(ch->_owner, grant);
        _grant = nullptr;
        if (!grant._used) {
            settle(*ch);
            return Served::Declined;
        }
        ++_inFlight;
        if (!grant._ok) {
            finish(*ch, TxResult::NotSent);
            return Served::Failed;
        }
        return Served::Taken;
    }

    /**
     * Принять send по разрешению. false — разрешение не текущее или уже использовано:
     * кадр отбрасывается. Ошибку контракта ловит assert.
     */
    [[nodiscard]] bool consume(TxGrant& grant) noexcept
    {
        const bool valid = _grant == &grant && !grant._used;
        assert(valid);
        if (!valid) {
            return false;
        }
        grant._used = true;
        return true;
    }

    /** Поставщик не принял кадр, уже засчитанный consume. */
    static void reject(TxGrant& grant) noexcept { grant._ok = false; }

    [[nodiscard]] static TxChannel& channelOf(TxGrant& grant) noexcept { return grant._channel; }

    /** Итог кадра у поставщика. Предусловие: канал Active и засчитан serveNext. */
    void finish(TxChannel& ch, TxResult result) noexcept
    {
        assert(ch._state == TxChannel::State::Active);
        assert(_inFlight != 0u);
        --_inFlight;
        ch._result = result;
        ch._state = TxChannel::State::Done;
        _done.pushBack(ch);
    }

    /** Снимок итогов → Idle или повтор → Done. Итоги, созданные внутри Done, ждут следующего вызова. */
    void deliver() noexcept
    {
        mem::List<TxChannel> batch;
        batch.takeAll(_done);
        while (TxChannel* ch = batch.popFront()) {
            const TxResult result = ch->_result;
            settle(*ch);
            if (ch->_done != nullptr) {
                ch->_done(ch->_owner, result);
            }
        }
    }

    /** Кадров у поставщика без итога. */
    [[nodiscard]] std::size_t inFlight() const noexcept { return _inFlight; }

private:
    void enqueue(TxChannel& ch) noexcept
    {
        ch._state = TxChannel::State::Queued;
        _levels[static_cast<uint8_t>(ch._prio)].pushBack(ch);
    }

    void settle(TxChannel& ch) noexcept
    {
        ch._state = TxChannel::State::Idle;
        if (ch._again) {
            ch._again = false;
            enqueue(ch);
        }
    }

    TxChannel* popNext() noexcept
    {
        for (auto& level : _levels) {
            if (TxChannel* ch = level.popFront()) {
                return ch;
            }
        }
        return nullptr;
    }

    mem::List<TxChannel> _levels[kPriorityLevels];
    mem::List<TxChannel> _done;
    TxGrant* _grant = nullptr;
    std::size_t _inFlight = 0;
};

static_assert(!std::is_polymorphic<TxChannel>::value, "TxChannel");

} // namespace comm
