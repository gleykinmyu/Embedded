#pragma once
#include "comm/proto.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "header.hpp"

namespace smcp::proto::ncp {

enum class State : uint8_t { Idle, Listen, Ready };

template<class Base>
class NcpProtocol : private comm::Proto<Base, Header::kId> {
public:
    explicit NcpProtocol(Base& base, MISC::time_t quiet = 50) noexcept
        : comm::Proto<Base, Header::kId>(base), _control(base), _quiet(quiet)
    {
        _control.disableTx();
    }

    State state() const noexcept { return _state; }
    bool conflict() const noexcept { return _blocked; }

    bool assign(base::addr_t address) noexcept
    {
        if (!address.isUnicast() || (_blocked && address == this->_lower.address())) return false;
        if (_state != State::Idle && address == this->_lower.address()) return true;
        reset();
        _control.setAddress(address);
        _blocked = false;
        _state = State::Listen;
        probe();
        return true;
    }

    void stop() noexcept { reset(); }

    void tick(MISC::time_t now) noexcept
    {
        if (_state == State::Idle || _blocked) return;
        if (!this->_lower.linkUp()) {
            reset();
            _state = State::Listen;
            probe();
        } else if (_sent) {
            _sent = false;
            _timer.start(now, _quiet);
        } else if (_timer.isRunning() && _timer.timedOut(now)) {
            _timer.stop();
            _state = State::Ready;
            _control.enableTx();
        }
    }

private:
    void reset() noexcept
    {
        this->cancel();
        _timer.stop();
        _control.disableTx();
        _state = State::Idle;
        _sent = false;
        ++_generation;
        if (!_generation) ++_generation;
    }

    void probe() noexcept { this->require(comm::Priority::Max); }

    void block() noexcept
    {
        reset();
        _blocked = true;
        _state = State::Listen;
    }

    void onEvent(base::Event event) override
    {
        if (event == base::Event::OwnSource && _state != State::Idle) block();
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, MISC::time_t) override
    {
        if (_blocked || _state == State::Idle || !meta.forMe || meta.broadcast ||
            meta.peer != base::addr_t::kNone) return;
        Header hdr{};
        reader.object(hdr);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || hdr.op != Op::Probe) return;
        if (_state == State::Listen) {
            // If our probe hasn't left yet the other claimant still needs to see it.
            const bool pending = this->queued();
            block();
            if (pending) probe();
        } else {
            this->require(comm::Priority::Max);
        }
    }

    void onWrite(MISC::time_t) override
    {
        const bool ready = _state == State::Ready;
        if (!this->send({}, Header{ready ? Op::Occupied : Op::Probe}, _generation))
            this->require(comm::Priority::Max);
    }

    void onDone(uintptr_t id, comm::TxResult result) override
    {
        if (!id || id != _generation || _blocked || _state == State::Idle) return;
        if (result == comm::TxResult::NotSent) {
            this->require(comm::Priority::Max);
        } else if (_state == State::Listen) {
            _sent = true;
        }
    }

    typename Base::Control _control;
    MISC::MsTimer _timer{};
    MISC::time_t _quiet;
    uintptr_t _generation = 0;
    State _state = State::Idle;
    bool _blocked = false;
    bool _sent = false;
};

} // namespace smcp::proto::ncp
