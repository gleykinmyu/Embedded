#pragma once
#include "detail/model/dirty.hpp"
#include "field.hpp"
#include "register_access.hpp"
#include <cassert>
#include <string_view>
#include <utility>

namespace modbus {
namespace detail {
template<class F, class... Ts>
inline constexpr bool contains = (std::is_same_v<F, Raw<Ts>> || ...);
template<class... Ts>
struct Unique;
template<>
struct Unique<> : std::true_type {};
template<class T, class... Ts>
struct Unique<T, Ts...> : std::bool_constant<!contains<Raw<T>, Ts...> && Unique<Ts...>::value> {};

template<class T>
inline constexpr bool deadband = requires { Policy<T>::threshold; };
template<class T>
inline constexpr bool validPolicy =
    !event<T> || std::is_same_v<Policy<T>, OnChange> || std::is_same_v<Policy<T>, Manual> ||
    (deadband<T> && !bits<Raw<T>>);

template<class F>
constexpr uint32_t fieldSpan(size_t n) {
    if constexpr (bits<F>)
        return uint32_t(n);
    else
        return uint32_t(F::kWidth) * (F::kPerItem ? uint32_t(n) : 1u);
}

template<size_t N, class... Ts>
consteval size_t packSpan() {
    constexpr auto total = (std::uint64_t{0} + ... + fieldSpan<Raw<Ts>>(N));
    static_assert(total <= UINT16_MAX, "area count does not fit uint16_t");
    return size_t(total);
}

template<class F, size_t N, class... Ts>
consteval uint16_t offsetOf() {
    static_assert(contains<F, Ts...>);
    uint32_t at = 0;
    bool found = false;
    ((found = found || std::is_same_v<F, Raw<Ts>>, at += found ? 0 : fieldSpan<Raw<Ts>>(N)), ...);
    return uint16_t(at);
}

template<class T>
constexpr bool validRegister() {
    using F = Raw<T>;
    if constexpr (Utf8Field<F>)
        return !event<T>;
    return (std::is_base_of_v<RegisterField<F::kWidth>, F> ||
            std::is_base_of_v<BlockField<F::kWidth>, F>) &&
           (!event<T> || (F::kPerItem && F::kWidth == 1));
}
} // namespace detail

// Access a shared bank under its RegisterAccess lock. Neither the bank nor
// its callbacks acquire that lock recursively.
template<size_t N, class H = Holding<>, class I = Input<>, class D = Discrete<>, class C = Coils<>>
class Bank;

template<size_t N, class... H, class... I, class... D, class... C>
class Bank<N, Holding<H...>, Input<I...>, Discrete<D...>, Coils<C...>> {
    static_assert(N && N <= UINT16_MAX);
    static_assert(detail::Unique<H..., I..., D..., C...>::value, "duplicate field");
    static_assert((!detail::event<H> && ...) && (!detail::event<C> && ...),
                  "only Input and Discrete are event sources");
    static_assert((detail::validRegister<H>() && ...) && (detail::validRegister<I>() && ...),
                  "Input events require one register per item");
    static_assert((detail::bits<detail::Raw<D>> && ...) && (detail::bits<C> && ...));
    static_assert((detail::validPolicy<I> && ...) && (detail::validPolicy<D> && ...));
    template<class F>
    static constexpr size_t limit() {
        if constexpr (detail::bits<F>)
            return N;
        else if constexpr (F::kPerItem)
            return N;
        else
            return F::kWidth;
    }
    template<class F>
    static constexpr size_t wordIndex(size_t i) {
        return offset<F>() + i * (F::kPerItem ? F::kWidth : 1);
    }
    template<class F, bool Dead = false>
    static consteval size_t eventIndex() {
        size_t at = 0;
        bool found = false;
        auto visit = [&]<class T>() {
            if constexpr (std::is_same_v<F, detail::Raw<T>>)
                found = true;
            if (!found && (Dead ? detail::deadband<T> : detail::event<T>))
                at += N;
        };
        (visit.template operator()<I>(), ...);
        (visit.template operator()<D>(), ...);
        return at;
    }

public:
    static constexpr uint32_t kNoAddr = Addresses::none;
    static constexpr uint16_t kHoldingRegs = detail::packSpan<N, H...>();
    static constexpr uint16_t kInputRegs = detail::packSpan<N, I...>();
    static constexpr uint16_t kDiscreteBits = detail::packSpan<N, D...>();
    static constexpr uint16_t kCoilBits = detail::packSpan<N, C...>();
    static constexpr size_t kDiscreteStorage = bit_storage_bytes(kDiscreteBits);
    static constexpr size_t kCoilStorage = bit_storage_bytes(kCoilBits);
    static constexpr size_t kAreaCount =
        bool(kHoldingRegs) + bool(kInputRegs) + bool(kDiscreteBits) + bool(kCoilBits);
    static constexpr auto kEventCountWide =
        uint32_t(N) *
        ((uint32_t{0} + ... + detail::event<I>)+(uint32_t{0} + ... + detail::event<D>));
    static_assert(kEventCountWide <= SIZE_MAX);
    static constexpr size_t kEventCount = size_t(kEventCountWide);
    static_assert(kAreaCount > 0);
    static_assert(kHoldingRegs <= SIZE_MAX / sizeof(uint16_t) &&
                  kInputRegs <= SIZE_MAX / sizeof(uint16_t));

    Bank() { dirty_.mark_all(); }
    void reset_for_test() {
        holding_.fill(0);
        input_.fill(0);
        discrete_.fill(0);
        coils_.fill(0);
        dirty_.clear();
        clearChanges();
    }

    template<class F>
    static constexpr bool has() {
        return detail::contains<F, H..., I..., D..., C...>;
    }
    template<class F>
    static constexpr bool hasEvent() {
        return ((detail::event<I> && std::is_same_v<F, detail::Raw<I>>) || ...) ||
               ((detail::event<D> && std::is_same_v<F, detail::Raw<D>>) || ...);
    }
    template<class F>
    static consteval size_t eventOffset() {
        static_assert(hasEvent<F>());
        return eventIndex<F>();
    }
    template<class F>
    static constexpr uint16_t offset() {
        static_assert(has<F>());
        if constexpr (detail::contains<F, H...>)
            return detail::offsetOf<F, N, H...>();
        else if constexpr (detail::contains<F, I...>)
            return detail::offsetOf<F, N, I...>();
        else if constexpr (detail::contains<F, D...>)
            return detail::offsetOf<F, N, D...>();
        else
            return detail::offsetOf<F, N, C...>();
    }

    template<class F>
    auto get(size_t i) const {
        static_assert(has<F>());
        assert(i < limit<F>());
        if constexpr (detail::bits<F>) {
            const auto* src = detail::contains<F, D...> ? discrete_.data() : coils_.data();
            return i < limit<F>() && get_bit(src, offset<F>() + i);
        } else {
            const auto* src = detail::contains<F, H...> ? holding_.data() : input_.data();
            if (i >= limit<F>())
                return decltype(detail::read<F>(src)){};
            return detail::read<F>(src + wordIndex<F>(i));
        }
    }

    template<class F, class V>
    bool set(size_t i, const V& value) requires detail::Utf8Field<F> {
        static_assert(detail::contains<F, H..., I...>);
        if (i >= N)
            return false;
        std::string_view text;
        if constexpr (std::is_array_v<V>) {
            // An array need not be terminated. Strip only trailing zero padding.
            size_t n = std::extent_v<V>;
            while (n && !value[n - 1])
                --n;
            text = std::string_view(value, n);
        } else if constexpr (std::is_pointer_v<V> || std::is_null_pointer_v<V>) {
            if (!value)
                return false;
            const char* str = value;
            size_t n = 0;
            while (n < F::kBytes && str[n])
                ++n;
            if (str[n])
                return false;
            text = std::string_view(str, n);
        } else {
            text = std::string_view(value);
        }
        auto* dst = detail::contains<F, H...> ? holding_.data() : input_.data();
        return F::encode(dst + wordIndex<F>(i), text.data(), text.size());
    }
    template<class F, class V>
    void set(size_t i, const V& value) requires (!detail::Utf8Field<F>) {
        static_assert(has<F>());
        assert(i < limit<F>());
        if (i >= limit<F>())
            return;
        if constexpr (hasEvent<F>()) {
            auto before = get<F>(i);
            store<F>(i, value);
            auto after = get<F>(i);
            (notify<F, I>(i, before, after), ...);
            (notify<F, D>(i, before, after), ...);
        } else
            store<F>(i, value);
    }
    template<class F, class V>
    bool set_and_mark(size_t i, const V& value) requires detail::Utf8Field<F> {
        if (!set<F>(i, value))
            return false;
        dirty_.mark(i);
        return true;
    }
    template<class F, class V>
    void set_and_mark(size_t i, const V& value) requires (!detail::Utf8Field<F>) {
        set<F>(i, value);
        if (i >= limit<F>())
            return;
        if constexpr (detail::bits<F>)
            dirty_.mark(i);
        else if constexpr (F::kPerItem)
            dirty_.mark(i);
        else
            dirty_.mark_all();
    }
    template<class F>
    void touch(size_t i) {
        static_assert(hasEvent<F>());
        assert(i < N);
        if (i >= N)
            return;
        const size_t index = eventOffset<F>() + i;
        changed_[index / 32] |= uint32_t(1) << (index % 32);
    }
    DirtyMask<N>& dirty() { return dirty_; }
    const DirtyMask<N>& dirty() const { return dirty_; }

    // Reset deadband baselines to the current values when attaching a bank.
    void clearChanges() {
        changed_.fill(0);
        (resetBaseline<I>(), ...);
    }
    template<class Fn>
    static void describe(Addresses a, Fn fn) {
        (describeField<I>(a, fn), ...);
        (describeField<D>(a, fn), ...);
    }
    template<class Fn>
    void drain(Fn fn) {
        for (size_t w = 0; w < changed_.size(); ++w) {
            auto mask = std::exchange(changed_[w], 0u);
            while (mask) {
                size_t idx = w * 32 + std::countr_zero(mask);
                mask &= mask - 1;
                (emit<I>(idx, fn), ...);
                (emit<D>(idx, fn), ...);
            }
        }
    }

    template<class Registrar>
    bool register_mb(Registrar& r, Addresses a) {
        if (!validBase(a.holding, kHoldingRegs) || !validBase(a.input, kInputRegs) ||
            !validBase(a.discrete, kDiscreteBits) || !validBase(a.coils, kCoilBits))
            return false;
        AreaSpec specs[kAreaCount]{};
        size_t p = 0;
        if constexpr (kHoldingRegs)
            specs[p++] = {AreaType::Holding, uint16_t(a.holding), kHoldingRegs,
                          holding_.data(),   &sink<H...>,         this};
        if constexpr ((detail::Utf8Field<H> || ...))
            specs[0].writeWords = &writeHolding;
        if constexpr (kInputRegs)
            specs[p++] = {AreaType::Input, uint16_t(a.input), kInputRegs, input_.data()};
        if constexpr (kDiscreteBits)
            specs[p++] = {AreaType::Discrete, uint16_t(a.discrete), kDiscreteBits,
                          discrete_.data()};
        if constexpr (kCoilBits)
            specs[p++] = {AreaType::Coils, uint16_t(a.coils), kCoilBits,
                          coils_.data(),   &sink<C...>,       this};
        return r.add_areas(specs, p);
    }
    template<class Registrar>
    bool register_mb(Registrar& r, uint32_t h, uint32_t i = kNoAddr, uint32_t d = kNoAddr,
                     uint32_t c = kNoAddr) {
        return register_mb(r, Addresses{h, i, d, c});
    }

private:
    // One aligned request replaces one text item. Reject crossing writes
    // before touching memory, including writes starting in a numeric field.
    static Result writeHolding(void* ctx, uint16_t off, uint16_t count, const uint16_t* src) {
        auto* dst = static_cast<Bank*>(ctx)->holding_.data() + off;
        Result result = Result::Ok;
        auto handle = [&]<class F>() {
            if constexpr (detail::Utf8Field<F>) {
                constexpr auto first = offset<F>();
                constexpr auto end = first + detail::fieldSpan<F>(N);
                if (off < end && uint32_t(off) + count > first) {
                    if (off < first || (off - first) % F::kWidth || count > F::kWidth)
                        result = Result::IllegalAddress;
                    else if (!F::replace(dst, src, count))
                        result = Result::IllegalValue;
                    return true;
                }
            }
            return false;
        };
        if (!(handle.template operator()<H>() || ...))
            std::memmove(dst, src, count * sizeof(uint16_t));
        return result;
    }

    static bool validBase(uint32_t base, uint16_t count) {
        return count ? base <= Addresses::none - count : base == kNoAddr;
    }
    template<class F, class V>
    void store(size_t i, const V& value) {
        if constexpr (detail::bits<F>) {
            auto* dst = detail::contains<F, D...> ? discrete_.data() : coils_.data();
            set_bit(dst, offset<F>() + i, static_cast<bool>(value));
        } else {
            auto* dst = detail::contains<F, H...> ? holding_.data() : input_.data();
            detail::write<F>(dst + wordIndex<F>(i), value);
        }
    }
    template<class F, class T, class V>
    void notify(size_t i, V before, V after) {
        if constexpr (std::is_same_v<F, detail::Raw<T>>) {
            if constexpr (detail::deadband<T>) {
                const auto base = std::bit_cast<V>(baseline_[eventIndex<F, true>() + i]);
                const auto delta = std::int32_t(after) - std::int32_t(base);
                constexpr std::int32_t threshold = detail::Policy<T>::threshold;
                if (delta >= threshold || delta <= -threshold)
                    touch<F>(i);
            } else if constexpr (std::is_same_v<detail::Policy<T>, OnChange>) {
                if (before != after)
                    touch<F>(i);
            }
        }
    }
    template<class T>
    void resetBaseline() {
        if constexpr (detail::deadband<T>) {
            using F = detail::Raw<T>;
            for (size_t i = 0; i < N; ++i)
                baseline_[eventIndex<F, true>() + i] = uint16_t(get<F>(i));
        }
    }
    template<class T, class Fn>
    static void describeField(Addresses a, Fn& fn) {
        if constexpr (detail::event<T>) {
            using F = detail::Raw<T>;
            constexpr bool bit = detail::bits<F>;
            fn(bit ? 2 : 4, (bit ? a.discrete : a.input) + offset<F>(), N, bit ? 1 : 2);
        }
    }
    template<class T, class Fn>
    void emit(size_t idx, Fn& fn) {
        if constexpr (detail::event<T>) {
            using F = detail::Raw<T>;
            constexpr auto start = eventOffset<F>();
            if (idx >= start && idx < start + N) {
                auto value = uint16_t(get<F>(idx - start));
                if constexpr (detail::deadband<T>)
                    baseline_[eventIndex<F, true>() + idx - start] = value;
                fn(idx, value);
            }
        }
    }

    template<class... Fs>
    static void sink(void* ctx, uint16_t rel, uint16_t count) {
        auto& self = *static_cast<Bank*>(ctx);
        (self.template markWritten<Fs>(rel, uint32_t(rel) + count), ...);
    }
    template<class F>
    void markWritten(uint32_t begin, uint32_t end) {
        constexpr uint32_t from = offset<F>(), to = from + detail::fieldSpan<F>(N);
        if (end <= from || begin >= to)
            return;
        if constexpr (std::is_base_of_v<BitField, F>) {
            const auto start = begin > from ? begin - from : 0;
            dirty_.mark_range(start, (end < to ? end : to) - from - start);
        } else if constexpr (!F::kPerItem)
            dirty_.mark_all();
        else {
            const auto start = ((begin > from ? begin : from) - from) / F::kWidth;
            const auto last = ((end < to ? end : to) - 1 - from) / F::kWidth;
            dirty_.mark_range(start, last - start + 1);
        }
    }

    std::array<uint16_t, kHoldingRegs> holding_{};
    std::array<uint16_t, kInputRegs> input_{};
    std::array<uint8_t, kDiscreteStorage> discrete_{};
    std::array<uint8_t, kCoilStorage> coils_{};
    DirtyMask<N> dirty_{};
    std::array<uint32_t, (kEventCountWide + 31u) / 32u> changed_{};
    std::array<uint16_t, N*(size_t{0} + ... + detail::deadband<I>)> baseline_{};
};
} // namespace modbus
