#pragma once

#include "bitsery/custom/serializer.hpp"
#include "comm/contract.hpp"
#include "comm/tx_channel.hpp"

namespace comm {

using Reader = bitsery::custom::Reader;

template<class Lower>
class IProto : public TxChannel {
public:
    using ProtoId = typename Lower::ProtoId;
    virtual ProtoId protoId() const noexcept = 0;
    virtual void onReceive(const typename Lower::Meta&, Reader&, MISC::time_t) = 0;
    virtual void onEvent(typename Lower::Event) {}

protected:
    explicit IProto(Lower& lower) noexcept : _lower(lower) {}
    ~IProto() = default;

    TxScheduler& scheduler() noexcept { return _lower.scheduler(); }
    void require(Priority priority) noexcept { scheduler().require(*this, priority); }
    Lower& _lower;
};

// nullptr denotes the single unkeyed transport endpoint.
template<class Lower, typename Lower::ProtoId Id = nullptr>
class Proto : public IProto<Lower> {
public:
    static constexpr auto kId = Id;
    typename Lower::ProtoId protoId() const noexcept final { return kId; }

protected:
    explicit Proto(Lower& lower) noexcept : IProto<Lower>(lower)
    {
        if constexpr (!std::is_same_v<decltype(Id), std::nullptr_t>) {
            static_assert(static_cast<std::size_t>(Id) < Lower::kKeys, "invalid protocol key");
        }
        lower.attach(kId, *this);
    }
    ~Proto() { this->_lower.detach(kId); }

    template<class Pdu>
    bool send(const typename Lower::Meta& meta, const Pdu& pdu, uintptr_t id = 0) noexcept
    {
        return forward({this, id}, meta, pdu);
    }

    template<class Pdu>
    bool forward(TxToken token, const typename Lower::Meta& meta, const Pdu& pdu) noexcept
    {
        if constexpr (!std::is_same_v<decltype(Id), std::nullptr_t>) {
            static_assert(pduFitsKey<Pdu, Id>(), "wrong PDU protocol");
        }
        return this->_lower.template transmitPdu<Id>(token, meta, pdu);
    }
};

} // namespace comm
