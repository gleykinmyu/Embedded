#pragma once
#include "buffer_index.hpp"
#include <array>
#include <span>
#include <type_traits>

namespace mem::detail {
template<class T, std::size_t N, class Mode, bool Bip>
class Buffer {
    using Size = std::size_t;
    static_assert(N > 0 && N <= SIZE_MAX / 2);
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T> &&
                  std::is_nothrow_copy_assignable_v<T>);
    // Ring cursors use two laps of N positions. Bip keeps the one-past-end
    // position too, so an empty buffer can restart at zero on either lap.
    static constexpr Size lap = N + Bip;
    using Index =
        std::conditional_t<(sizeof(Size) == 2 && lap <= 128), std::uint8_t,
                           std::conditional_t<(sizeof(Size) == 2), std::uint16_t, std::uint32_t>>;
    static_assert(lap - 1 <= Index(-1) / 2);
    using Cursor = BufferIndex<Index, Mode>;
    struct NoMark {};
    std::array<T, N> data;
    Cursor head, tail;
    [[no_unique_address]] std::conditional_t<Bip, Cursor, NoMark> mark;
    bool pending = false;

    static constexpr bool masked = !Bip && (N & (N - 1)) == 0;
    static Size offset(Index x) noexcept {
        if constexpr (masked)
            return x & (N - 1);
        return x >= lap ? x - lap : x;
    }
    static bool crossed(Index h, Index t) noexcept { return (h >= lap) != (t >= lap); }
    static Index advance(Index x, Size n) noexcept {
        if constexpr (masked)
            return Index((x + n) & (2 * N - 1));
        // A contiguous operation reaches at most the end of this lap.
        if constexpr (!Bip)
            if (x >= lap && n == N - offset(x))
                return 0;
        return Index(x + n);
    }
    // Only the producer reserves. It cannot change tail before commit.
    std::span<T> claim(Size n) noexcept {
        if (!n || n > N || pending)
            return {};
        auto t = tail.load(), h = head.load();
        Size a = offset(h), b = offset(t);
        if (crossed(h, t)) {
            Size limit = a;
            if constexpr (Bip)
                if (a == mark.load())
                    limit = N;
            if (n > limit - b)
                return {};
        } else if (n > N - b) {
            if constexpr (!Bip)
                return {};
            if (h != t && n > a)
                return {};
            b = 0;
        }
        pending = true;
        return {data.data() + b, n};
    }
    void publish(T* start, Size n) noexcept {
        auto t = tail.load();
        if constexpr (Bip)
            if (start == data.data() && offset(t) != 0) {
                // The consumer sees the old end only after acquiring the new
                // tail. It cannot be replaced until head changes laps too.
                mark.store(Index(offset(t)));
                t = t >= lap ? 0 : Index(lap);
            }
        tail.store(advance(t, n));
        pending = false;
    }
    struct View {
        Index start;
        Size count;
    };
    View front() const noexcept {
        auto h = head.load(), t = tail.load();
        if (!crossed(h, t))
            return {h, offset(t) - offset(h)};
        if constexpr (Bip) {
            Size end = mark.load();
            if (offset(h) == end)
                return {Index(t >= lap ? lap : 0), offset(t)};
            return {h, end - offset(h)};
        }
        return {h, N - offset(h)};
    }

public:
    Buffer() noexcept = default;
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    class Reservation {
        friend class Buffer;
        Buffer* owner;
        std::span<T> space;
        Reservation(Buffer& q, Size n) noexcept : owner(&q), space(q.claim(n)) {
            if (space.empty())
                owner = nullptr;
        }

    public:
        Reservation(const Reservation&) = delete;
        Reservation& operator=(const Reservation&) = delete;
        ~Reservation() noexcept { cancel(); }
        explicit operator bool() const noexcept { return owner != nullptr; }
        std::span<T> bytes() const noexcept { return space; }
        void cancel() noexcept {
            if (owner)
                owner->pending = false;
            owner = nullptr;
            space = {};
        }
        [[nodiscard]] bool commit(Size n) noexcept {
            if (!owner || n > space.size())
                return false;
            if (!n) {
                cancel();
                return true;
            }
            owner->publish(space.data(), n);
            owner = nullptr;
            space = {};
            return true;
        }
    };
    static constexpr Size capacity() noexcept { return N; }
    Size size() const noexcept {
        auto h = head.load(), t = tail.load();
        if (!crossed(h, t))
            return offset(t) - offset(h);
        if constexpr (Bip)
            return mark.load() - offset(h) + offset(t);
        return N - offset(h) + offset(t);
    }
    bool empty() const noexcept { return head.load() == tail.load(); }
    [[nodiscard]] Reservation reserve(Size n) noexcept { return Reservation(*this, n); }
    [[nodiscard]] std::span<const T> peek() const noexcept {
        auto v = front();
        return {data.data() + offset(v.start), v.count};
    }
    [[nodiscard]] bool consume(Size n) noexcept {
        if (!n)
            return true;
        auto v = front();
        if (n > v.count)
            return false;
        head.store(advance(v.start, n));
        return true;
    }
    [[nodiscard]] bool push(const T& x) noexcept {
        // UART interrupt fast path. No lease or second tail load for one element.
        if constexpr (!Bip) {
            if (pending)
                return false;
            auto t = tail.load(), h = head.load();
            if (crossed(h, t) && offset(h) == offset(t))
                return false;
            data[offset(t)] = x;
            tail.store(advance(t, 1));
            return true;
        }
        auto r = reserve(1);
        if (!r)
            return false;
        r.bytes()[0] = x;
        return r.commit(1);
    }
    [[nodiscard]] bool pop(T& x) noexcept {
        if constexpr (!Bip) {
            auto h = head.load();
            if (h == tail.load())
                return false;
            x = data[offset(h)];
            head.store(advance(h, 1));
            return true;
        }
        auto v = front();
        if (!v.count)
            return false;
        x = data[offset(v.start)];
        head.store(advance(v.start, 1));
        return true;
    }
    Size write(std::span<const T> src) noexcept {
        Size n = 0;
        while (n < src.size() && push(src[n]))
            ++n;
        return n;
    }
    Size read(std::span<T> dst) noexcept {
        Size n = 0;
        while (n < dst.size() && pop(dst[n]))
            ++n;
        return n;
    }
    // Requires quiescent endpoints. Never invalidate an outstanding lease.
    bool clear() noexcept {
        if (pending)
            return false;
        head.store(0);
        tail.store(0);
        return true;
    }
};
}
