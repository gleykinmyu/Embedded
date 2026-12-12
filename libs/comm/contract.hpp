#pragma once

#include <cstddef>
#include <type_traits>

namespace comm {

template<class Lower> class IProto;

template <class S, class = void>
struct IsService : std::false_type {};

template <class S>
struct IsService<S, std::void_t<typename S::Meta, typename S::Upper, typename S::Event,
                                typename S::ProtoId, decltype(S::kPayloadBits)>>
    : std::bool_constant<std::is_same_v<IProto<S>, typename S::Upper>
                         && std::is_convertible_v<decltype(S::kPayloadBits), std::size_t>> {};

/** У PDU есть ключ Pdu::kId. Составной кадр верхнего слоя его не имеет (R24). */
template <class Pdu, class = void>
struct HasPduId : std::false_type {};

template <class Pdu>
struct HasPduId<Pdu, std::void_t<decltype(Pdu::kId)>> : std::true_type {};

/** Протокол с ключом Key принимает Pdu: ключа нет или он совпадает. */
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
