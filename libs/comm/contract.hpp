/**
 * @file comm/contract.hpp
 * @brief comm::IsService — проверка контракта нижнего сервиса при компиляции (R5, R14, R20).
 *
 * Сервис объявляет:
 *   using Meta;                           метаданные передачи и приёма (R13)
 *   using Upper;                          интерфейс вверх, наследник IUpper<Meta> (R25)
 *   static constexpr size_t kPayloadBits; бюджет кадра для верхнего (R14)
 * Порт сервис объявляет сам: у сервиса с ключом он параметризован ключом (R24).
 *
 * Верхний слой проверяет нижний одной строкой:
 *   static_assert(comm::IsService<Lower>::value, "Lower is not a comm service");
 */

#pragma once

#include <cstddef>
#include <type_traits>

#include "comm/upper.hpp"

namespace comm {

template <class S, class = void>
struct IsService : std::false_type {};

template <class S>
struct IsService<S, std::void_t<typename S::Meta, typename S::Upper, decltype(S::kPayloadBits)>>
    : std::bool_constant<std::is_base_of_v<IUpper<typename S::Meta>, typename S::Upper>
                         && std::is_convertible_v<decltype(S::kPayloadBits), std::size_t>> {};

/** У PDU есть ключ Pdu::kId. Составной кадр верхнего слоя его не имеет (R24). */
template <class Pdu, class = void>
struct HasPduId : std::false_type {};

template <class Pdu>
struct HasPduId<Pdu, std::void_t<decltype(Pdu::kId)>> : std::true_type {};

/** Порт с ключом Key принимает Pdu: ключа нет или он совпадает. */
template <class Pdu, auto Key>
constexpr bool pduFitsKey() noexcept
{
    if constexpr (HasPduId<Pdu>::value) {
        return Pdu::kId == Key;
    } else {
        return true;
    }
}

} // namespace comm
