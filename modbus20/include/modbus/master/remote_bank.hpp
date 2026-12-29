#pragma once
#include "master.hpp"
#include <modbus/bank.hpp>
#include <type_traits>
#include <string_view>

namespace modbus::master {
// A non-owning typed view. No shadow Bank or cache per device.
template<class Bank>
class RemoteBank;
template<size_t N, class... H, class... I, class... D, class... C>
class RemoteBank<modbus::Bank<N, modbus::Holding<H...>, modbus::Input<I...>, modbus::Discrete<D...>,
                              modbus::Coils<C...>>> {
    using B = modbus::Bank<N, modbus::Holding<H...>, modbus::Input<I...>, modbus::Discrete<D...>,
                           modbus::Coils<C...>>;
    uint8_t id;
    modbus::Addresses addr;
    template<class F>
    static constexpr uint8_t fc() {
        static_assert(B::template has<F>());
        if constexpr (modbus::detail::contains<F, C...>)
            return 1;
        if constexpr (modbus::detail::contains<F, D...>)
            return 2;
        if constexpr (modbus::detail::contains<F, H...>)
            return 3;
        return 4;
    }
    template<class F>
    static constexpr unsigned width() {
        if constexpr (fc<F>() <= 2)
            return 1;
        else {
            static_assert(F::kPerItem, "BlockField requires explicit block access");
            return F::kWidth;
        }
    }
    template<class F>
    uint32_t at(size_t i) const {
        constexpr auto fn = fc<F>();
        auto a = fn == 1   ? addr.coils
                 : fn == 2 ? addr.discrete
                 : fn == 3 ? addr.holding
                           : addr.input;
        if (!id || id > 247 || i >= N || a >= 65536)
            return 65536;
        return a + B::template offset<F>() + uint32_t(i) * width<F>();
    }

public:
    RemoteBank(uint8_t unit, modbus::Addresses a) : id(unit), addr(a) {}
    template<class F, class M>
    bool read(M& m, uint32_t now, size_t i) const {
        static_assert(width<F>() <= 125, "one FC03/04 per field");
        auto a = at<F>(i);
        return a < 65536 && m.submit(now, id, fc<F>(), uint16_t(a), width<F>());
    }
    template<class F, class M, class T>
    bool result(const M& m, size_t i, T& value) const {
        auto a = at<F>(i);
        if (a >= 65536 || !m.matches(id, fc<F>(), uint16_t(a), width<F>()))
            return false;
        if constexpr (fc<F>() <= 2)
            return m.bit(0, value);
        else {
            auto words = m.values();
            if constexpr (modbus::detail::Utf8Field<F>) {
                uint16_t validated[F::kWidth];
                if (!F::replace(validated, words, F::kWidth))
                    return false;
            }
            value = modbus::detail::read<F>(words);
            return true;
        }
    }
    template<class F, class M, class V>
        requires(fc<F>() == 1 || fc<F>() == 3)
    bool write(M& m, uint32_t now, size_t i, const V& v) const {
        auto a = at<F>(i);
        if (a >= 65536)
            return false;
        constexpr auto w = width<F>();
        static_assert(w <= 123, "one FC16 per field");
        uint16_t words[w]{};
        if constexpr (fc<F>() == 1)
            words[0] = bool(v);
        else if constexpr (modbus::detail::Utf8Field<F>) {
            // No temporary Bank. Pass an explicit byte length to the shared codec.
            std::string_view s;
            if constexpr (std::is_array_v<V>) {
                size_t n = std::extent_v<V>;
                while (n && !v[n - 1])
                    --n;
                s = std::string_view(v, n);
            } else if constexpr (std::is_pointer_v<V> || std::is_null_pointer_v<V>) {
                const char* p = v;
                if (!p)
                    return false;
                size_t n = 0;
                while (n < F::kBytes && p[n])
                    ++n;
                if (p[n])
                    return false;
                s = std::string_view(p, n);
            } else
                s = std::string_view(v);
            if (!F::encode(words, s.data(), s.size()))
                return false;
        } else {
            using Value = decltype(modbus::detail::read<F>(words));
            const Value typed = v;
            modbus::detail::write<F>(words, typed);
        }
        constexpr unsigned fn =
            fc<F>() == 1 ? 5 : (w == 1 && !modbus::detail::Utf8Field<F> ? 6 : 16);
        return m.submit(now, id, fn, uint16_t(a), w, words);
    }
    template<class F, class M>
        requires(B::template hasEvent<F>() || fc<F>() == 1)
    bool watch(M& m, uint32_t now, uint8_t priority) const {
        auto a = at<F>(0);
        return N <= 245 && a < 65536 &&
               m.subscribe(now, id, fc<F>(), uint16_t(a), uint8_t(N), priority);
    }
    template<class F>
        requires(B::template hasEvent<F>() || fc<F>() == 1)
    bool event(uint8_t sender, const Event& e, size_t& i, uint16_t& value) const {
        auto first = at<F>(0);
        if (sender != id || e.type != fc<F>() || e.address < first || e.address - first >= N ||
            !e.value(value))
            return false;
        i = e.address - first;
        return true;
    }
};
} // namespace modbus::master
