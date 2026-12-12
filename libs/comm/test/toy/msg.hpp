// Minimal second header to exercise nested datagrams independently of SMCP.
#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "comm/comm.hpp"
#include "pass.hpp"

namespace toy {

struct MsgMeta {
    addr_t peer = 0;
    bool broadcast = false;
};

struct MsgHeader {
    uint8_t key = 0;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::reservedBits<2>(s);
        bitsery::custom::putBits<2>(s, key);
        bitsery::custom::reservedBits<4>(s);
    }
};

template <typename Lower>
class Msg : private comm::Proto<Lower, PassKey::Msg> {
public:
    using Meta = MsgMeta;
    using Upper = comm::IProto<Msg>;
    using ProtoId = uint8_t;
    using Event = comm::LinkEvent;
    using comm::Proto<Lower, PassKey::Msg>::scheduler;
    static constexpr std::size_t kHeaderBits = 8;
    static_assert(Lower::kPayloadBits > kHeaderBits, "Msg: lower frame too small");
    static constexpr std::size_t kPayloadBits = Lower::kPayloadBits - kHeaderBits;
    static constexpr uint8_t kKeys = 4;

    explicit Msg(Lower& lower) noexcept : comm::Proto<Lower, PassKey::Msg>(lower) {}

private:
    template<class Service, typename Service::ProtoId> friend class comm::Proto;
    template<uint8_t Key, class Pdu>
    bool transmitPdu(comm::TxToken token, const Meta& meta, const Pdu& pdu) noexcept
    {
        static_assert(Key < kKeys);
        const MsgHeader hdr{Key};
        return this->forward(token, {meta.peer, meta.broadcast}, comm::Frame{hdr, pdu});
    }

    void attach(uint8_t key, Upper& upper) noexcept
    {
        assert(_uppers[key] == nullptr);
        _uppers[key] = &upper;
    }

    void detach(uint8_t key) noexcept { _uppers[key] = nullptr; }

    void onReceive(const PassMeta& meta, comm::Reader& reader, MISC::time_t now) override
    {
        MsgHeader header{};
        reader.object(header);
        if (reader.adapter().error() == bitsery::ReaderError::NoError && _uppers[header.key])
            _uppers[header.key]->onReceive({meta.peer, meta.broadcast}, reader, now);
    }

    Upper* _uppers[kKeys]{};
};

} // namespace toy
