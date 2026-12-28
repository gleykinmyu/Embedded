#pragma once
#include "utf8.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace modbus {
using std::size_t;
using std::uint16_t;
using std::uint32_t;

template<size_t W>
struct RegisterField {
    static_assert(W && W <= UINT16_MAX);
    static constexpr size_t kWidth = W;
    static constexpr bool kPerItem = true;
};

template<size_t W>
struct BlockField {
    static_assert(W && W <= UINT16_MAX);
    static constexpr size_t kWidth = W;
    static constexpr bool kPerItem = false;
};

struct BitField {};
using Bit = BitField;
template<size_t N>
using Registers = RegisterField<N>;
using U16 = RegisterField<1>;
struct I16 : RegisterField<1> {};

enum class WordOrder { HighFirst, LowFirst };

namespace detail {
template<class F>
concept Utf8Field = requires {
    F::kBytes;
    requires std::is_base_of_v<Utf8String<F::kBytes>, F>;
};

template<class T, WordOrder O>
struct DoubleWord : RegisterField<2> {
    using Value = T;
    static constexpr WordOrder order = O;
    static_assert(sizeof(T) == 4);
    static_assert(O == WordOrder::HighFirst || O == WordOrder::LowFirst);
};
template<class F>
concept TypedWordPair = requires {
    typename F::Value;
    F::order;
    requires std::is_base_of_v<DoubleWord<typename F::Value, F::order>, F>;
    requires(F::kWidth == 2);
};
} // namespace detail

template<WordOrder O = WordOrder::HighFirst>
using U32 = detail::DoubleWord<uint32_t, O>;
template<WordOrder O = WordOrder::HighFirst>
using I32 = detail::DoubleWord<std::int32_t, O>;
template<WordOrder O = WordOrder::HighFirst>
using F32 = detail::DoubleWord<float, O>;

template<class... F>
struct Holding {};
template<class... F>
struct Input {};
template<class... F>
struct Discrete {};
template<class... F>
struct Coils {};

struct OnChange {};
struct Manual {};
template<uint16_t Steps>
struct Deadband {
    static_assert(Steps > 0);
    static constexpr uint16_t threshold = Steps;
};

template<class F, class Policy = OnChange>
struct Event {};

namespace detail {
template<class T>
struct FieldTraits {
    using Field = T;
    using Policy = void;
};
template<class F, class P>
struct FieldTraits<Event<F, P>> {
    using Field = F;
    using Policy = P;
    static_assert(!std::is_void_v<P>);
};
template<class T>
using Raw = typename FieldTraits<T>::Field;
template<class T>
using Policy = typename FieldTraits<T>::Policy;
template<class T>
inline constexpr bool event = !std::is_void_v<Policy<T>>;
template<class T>
inline constexpr bool bits = std::is_base_of_v<BitField, T>;

template<class F>
auto read(const uint16_t* data) {
    if constexpr (Utf8Field<F>) {
        return F::decode(data);
    } else if constexpr (std::is_base_of_v<I16, F>) {
        return std::bit_cast<std::int16_t>(data[0]);
    } else if constexpr (TypedWordPair<F>) {
        constexpr size_t high = F::order == WordOrder::HighFirst ? 0 : 1;
        return std::bit_cast<typename F::Value>(uint32_t(data[high]) << 16 | data[1 - high]);
    } else if constexpr (F::kPerItem && F::kWidth > 1) {
        std::array<uint16_t, F::kWidth> out{};
        for (size_t w = 0; w < F::kWidth; ++w)
            out[w] = data[w];
        return out;
    } else {
        return data[0];
    }
}

template<class F, class V>
void write(uint16_t* data, const V& value) {
    if constexpr (TypedWordPair<F>) {
        constexpr size_t high = F::order == WordOrder::HighFirst ? 0 : 1;
        const auto raw = std::bit_cast<uint32_t>(static_cast<typename F::Value>(value));
        data[high] = uint16_t(raw >> 16);
        data[1 - high] = uint16_t(raw);
    } else if constexpr (F::kPerItem && F::kWidth > 1) {
        for (size_t w = 0; w < F::kWidth; ++w)
            data[w] = value[w];
    } else {
        data[0] = static_cast<uint16_t>(value);
    }
}
} // namespace detail
} // namespace modbus
