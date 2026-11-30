/**
 * @file comm/protocol.hpp
 * @brief comm::Protocol — статический уровень над конкретным нижним слоем.
 *
 * Имя Protocol, а не Proto: comm::Proto<Frame> уже занят прежним листом
 * (container.hpp) и используется Node, Session и старыми тестами.
 *
 * Protocol<Lower> — это Protocol<Lower, void>: только нижний слой.
 * Protocol<Lower, Upper> хранит ещё невладеющую ссылку на один верхний объект.
 * Upper не обязан быть Protocol. Ему достаточно метода, который вызывает
 * конкретный наследник.
 *
 * requestTx и cancelTx у обеих форм — одна реализация в ProtocolLink.
 * Кадр собирает конкретный протокол и сразу отдаёт его в lower().send.
 * Форматов заголовков, Bitsery, диспетчеризации и автоматов здесь нет.
 */

#pragma once

#include <type_traits>

#include "comm/tx_job.hpp"

namespace comm {

/** Общая связь с нижним слоем. Сама по себе уровень протокола не образует. */
template <typename Lower>
class ProtocolLink {
public:
    ProtocolLink(const ProtocolLink&) = delete;
    ProtocolLink& operator=(const ProtocolLink&) = delete;

    bool requestTx(TxJob& job) noexcept { return _lower.requestTx(job); }
    bool cancelTx(TxJob& job) noexcept { return _lower.cancelTx(job); }

protected:
    explicit ProtocolLink(Lower& lower) noexcept
        : _lower(lower)
    {}

    [[nodiscard]] Lower& lower() noexcept { return _lower; }

private:
    Lower& _lower;
};

template <typename Lower, typename Upper = void>
class Protocol : public ProtocolLink<Lower> {
public:
    using lower_type = Lower;
    using upper_type = Upper;

    Protocol(const Protocol&) = delete;
    Protocol& operator=(const Protocol&) = delete;

protected:
    Protocol(Lower& lower, Upper& upper) noexcept
        : ProtocolLink<Lower>(lower)
        , _upper(upper)
    {}

    [[nodiscard]] Upper& upper() noexcept { return _upper; }

private:
    Upper& _upper;
};

template <typename Lower>
class Protocol<Lower, void> : public ProtocolLink<Lower> {
public:
    using lower_type = Lower;
    using upper_type = void;

    Protocol(const Protocol&) = delete;
    Protocol& operator=(const Protocol&) = delete;

protected:
    explicit Protocol(Lower& lower) noexcept
        : ProtocolLink<Lower>(lower)
    {}
};

static_assert(std::is_same<Protocol<int>, Protocol<int, void>>::value, "Protocol<Lower>");

} // namespace comm
