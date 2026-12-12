#pragma once
#include "comm/proto.hpp"
#include "comm/frame.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "header.hpp"

namespace smcp::proto::fault {

struct Listener {
    virtual void onFault(base::addr_t peer, uint8_t detail, const Name& name) = 0;
protected:
    ~Listener() = default;
};

template<class Base>
class FaultProtocol : private comm::Proto<Base, Header::kId> {
public:
    FaultProtocol(Base& base, const Name& name, Listener* listener = nullptr) noexcept
        : comm::Proto<Base, Header::kId>(base), _name(name), _listener(listener) {}

    [[nodiscard]] bool report(uint8_t detail) noexcept
    {
        if (this->queued() || !this->_lower.isReady()) return false;
        _detail = detail;
        this->require(comm::Priority::High);
        return true;
    }

    void stop() noexcept { this->cancel(); }

private:
    void onWrite(MISC::time_t) override
    {
        if (!this->send({base::addr_t::kBroadcast}, comm::Frame{Header{_detail}, _name}))
            this->require(comm::Priority::High);
    }

    void onEvent(base::Event event) override
    {
        if (event == base::Event::Down) stop();
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, MISC::time_t) override
    {
        if (!_listener || !meta.broadcast || !meta.peer.isUnicast()) return;
        Header header{};
        Name name{};
        reader.object(header);
        reader.object(name);
        if (reader.adapter().error() == bitsery::ReaderError::NoError)
            _listener->onFault(meta.peer, header.detail, name);
    }

    const Name& _name;
    Listener* _listener;
    uint8_t _detail = 0;
};

} // namespace smcp::proto::fault
