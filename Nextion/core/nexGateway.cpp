#include "nexGateway.hpp"
#include "nexDebug.hpp"

namespace nex
{
//===============================================
// RxFramer
//===============================================

void RxFramer::reset() noexcept {
    _state = State::WaitHeader;
    _remaining = 0;
    _terms = 0;
    _error = Error::None;
    frame.length = 0;
}

RxFramer::Error RxFramer::takeError() noexcept {
    const Error result = _error;
    _error = Error::None;
    return result;
}

void RxFramer::beginFrame(uint8_t header) noexcept {
    _state = State::WaitHeader;
    _terms = 0;
    frame.length = 0;
    if (header == Physical::TERM_BYTE)
        return;
    frame.header = header;
    frame.length = 1;
    const uint16_t length = msg::frameLength(header);
    if (header == msg::evUser::Header || header == msg::evUserComp::Header) {
        _state = State::ReadLength;
    } else if (header == msg::evSystem::StartupByte) {
        _state = State::ZeroPrefix;
    } else if (length == msg::kVariableLength) {
        _state = State::CollectTerminated;
    } else {
        _remaining = msg::payloadSize(length);
        _state = _remaining != 0u ? State::CollectPayload : State::WaitTerminator;
    }
}

bool RxFramer::complete(bool extendedTouch) noexcept {
    _state = State::WaitHeader;
    _terms = 0;
    const bool invalidTouch =
        (frame.header == msg::evTouch::Header && frame.payload[2] > (extendedTouch ? 2u : 1u))
        || ((frame.header == static_cast<uint8_t>(msg::evTouchXY::Mode::Awake)
             || frame.header == static_cast<uint8_t>(msg::evTouchXY::Mode::Sleep))
            && frame.payload[4] > 1u);
    if (invalidTouch) {
        _error = Error::Malformed;
        frame.length = 0;
        return false;
    }
    return true;
}

bool RxFramer::appendByte(uint8_t byte, bool extendedTouch) noexcept {
    const bool terminator = byte == Physical::TERM_BYTE;
    switch (_state) {
    case State::WaitHeader:
        beginFrame(byte);
        return false;

    case State::ZeroPrefix:
        // 00 FF FF FF is a status. 00 00 00 FF FF FF reports startup.
        if (byte == msg::evSystem::StartupByte) {
            frame.payload[0] = byte;
            ++frame.length;
            _remaining = 1;
            _state = State::CollectPayload;
            return false;
        }
        if (terminator) {
            _state = State::WaitTerminator;
            _terms = 1;
        } else {
            _error = Error::Malformed;
            _state = State::Resync;
        }
        return false;

    case State::ReadLength:
        _remaining = byte;
        if (_remaining >= RxFrame::MAX_PAYLOAD) {
            _error = Error::Overflow;
            _state = State::SkipPayload;
        } else if (frame.header == msg::evUserComp::Header && byte < msg::evUserComp::RouteLength) {
            _error = Error::Malformed;
            _state = _remaining != 0u ? State::SkipPayload : State::Resync;
        } else {
            frame.payload[0] = byte;
            ++frame.length;
            _state = _remaining != 0u ? State::CollectPayload : State::WaitTerminator;
        }
        return false;

    case State::CollectPayload:
        if (frame.header == msg::evSystem::StartupByte && byte != msg::evSystem::StartupByte) {
            _error = Error::Malformed;
            _state = State::Resync;
            _terms = terminator ? 1u : 0u;
            return false;
        }
        frame.payload[msg::payloadSize(frame.length)] = byte;
        ++frame.length;
        if (--_remaining == 0u)
            _state = State::WaitTerminator;
        return false;

    case State::WaitTerminator:
        if (terminator)
            return ++_terms == Physical::TERM_COUNT && complete(extendedTouch);
        break;

    case State::CollectTerminated:
        if (terminator)
            return ++_terms == Physical::TERM_COUNT && complete(extendedTouch);
        if (msg::payloadSize(frame.length) + _terms >= RxFrame::MAX_PAYLOAD) {
            _error = Error::Overflow;
            _state = State::Resync;
            _terms = 0;
            return false;
        }
        while (_terms != 0u) {
            frame.payload[msg::payloadSize(frame.length)] = Physical::TERM_BYTE;
            ++frame.length;
            --_terms;
        }
        frame.payload[msg::payloadSize(frame.length)] = byte;
        ++frame.length;
        return false;

    case State::SkipPayload:
        if (--_remaining == 0u) {
            // Consume the expected terminator before accepting another header.
            _state = State::Resync;
            _terms = 0;
        }
        return false;

    case State::Resync:
        if (!terminator)
            _terms = 0;
        else if (++_terms == Physical::TERM_COUNT)
            _state = State::WaitHeader;
        return false;
    }

    // A non-terminator may be the first byte of the next frame.
    _error = Error::Malformed;
    beginFrame(byte);
    return false;
}

//===============================================
// TranslateMessage
//===============================================

void TranslateMessage(const RxFrame& f, Message& out)
{
    const uint8_t h = f.header;

    // Длину кадра уже проверил `RxFramer`. `0x00`: status (1) или startup (3).
    if (msg::evSystem::startup(h, f.length)) {
        out = msg::evSystem{msg::evSystem::Code::StartupPreamble};
        return;
    }

    switch (h) {
    case msg::evUser::Header: {
        auto& e = out.emplace<msg::evUser>();
        e.length = f.payload[0];
        std::memcpy(e.data, f.payload + 1u, e.length);
        return;
    }
    case msg::evUserComp::Header: {
        auto& e = out.emplace<msg::evUserComp>();
        e.route = WireRoute{f.payload[1], f.payload[2]};
        e.length = f.payload[0] - msg::evUserComp::RouteLength;
        std::memcpy(e.data, f.payload + 1u + msg::evUserComp::RouteLength, e.length);
        return;
    }
    case msg::getString::Header: {
        msg::getString s{};
        s.length = msg::payloadSize(f.length);
        if (s.length > 0u)
            std::memcpy(s.chars, f.payload, s.length);
        out = s;
        return;
    }
    case msg::getNumeric::Header: {
        const uint32_t bits = uint32_t(f.payload[0])
            | (uint32_t(f.payload[1]) << 8) | (uint32_t(f.payload[2]) << 16)
            | (uint32_t(f.payload[3]) << 24);
        const auto value = bits <= 0x7fffffffu ? static_cast<int32_t>(bits)
            : -1 - static_cast<int32_t>(~bits);
        out = msg::getNumeric{value};
        return;
    }
    case msg::evTouch::Header:
        out = msg::evTouch{
            WireRoute{f.payload[0], f.payload[1]},
            static_cast<TouchState>(f.payload[2]),
        };
        return;
    case static_cast<uint8_t>(msg::evTouchXY::Mode::Awake):
    case static_cast<uint8_t>(msg::evTouchXY::Mode::Sleep):
        out = msg::evTouchXY{
            static_cast<msg::evTouchXY::Mode>(h),
            WirePoint{
                static_cast<Coord>((uint16_t(f.payload[0]) << 8) | f.payload[1]),
                static_cast<Coord>((uint16_t(f.payload[2]) << 8) | f.payload[3]),
            },
            static_cast<TouchState>(f.payload[4]),
        };
        return;
    case msg::evPage::Header:
        out = msg::evPage{f.payload[0]};
        return;
    case static_cast<uint8_t>(msg::evTransparent::Code::BlockComplete):
    case static_cast<uint8_t>(msg::evTransparent::Code::ReadyToReceive):
        out = msg::evTransparent{static_cast<msg::evTransparent::Code>(h)};
        return;
    case static_cast<uint8_t>(msg::evSystem::Code::AutoEnteredSleepMode):
    case static_cast<uint8_t>(msg::evSystem::Code::AutoWakeFromSleep):
    case static_cast<uint8_t>(msg::evSystem::Code::NextionReady):
    case static_cast<uint8_t>(msg::evSystem::Code::StartMicroSdUpgrade):
        out = msg::evSystem{static_cast<msg::evSystem::Code>(h)};
        return;
    default:
        if (h <= msg::Status::Overflow)
            out = msg::Status{static_cast<msg::Status::Code>(h)};
        else
            out = msg::Status{msg::Status::Code::Unrecognized_Header};
        return;
    }
}

//===============================================
// TxFramer
//===============================================

void TxFramer::reset() noexcept {
    _state = State::Idle;
    frame.length = 0;
    _pos = 0;
    _rawData = nullptr;
    _rawLen = 0u;
}

bool TxFramer::isIdle() const noexcept {
    return _state == State::Idle && frame.length == 0u;
}

bool TxFramer::beginRaw(const uint8_t* data, size_t len) noexcept {
    if (!isIdle() || data == nullptr || len == 0u)
        return false;
    _rawData = data;
    _rawLen = len;
    _pos = 0;
    _state = State::RawPayload;
    return true;
}

TxFramer::Status TxFramer::tick(wire::Port& stream) noexcept {
    if (!stream.isOpen())
        return Status::Closed;

    if (_state == State::Idle && frame.length > 0u) {
        std::memcpy(frame.payload + frame.length, Physical::FRAME_TERMINATORS, Physical::TERM_COUNT);
        frame.length += Physical::TERM_COUNT;
        _state = State::FramePayload;
    }

    while (_state == State::FramePayload) {
        const auto sent = wire::write(stream, frame.payload + _pos, static_cast<size_t>(frame.length - _pos));
        const size_t w = sent.count;
        if (sent.failed()) {
            _totalWritten += w;
            return Status::Closed;
        }
        if (w == 0u)
            return Status::WaitTxSpace;
        _pos += w;
        _totalWritten += w;
        if (_pos >= frame.length) {
            reset();
            return Status::OK;
        }
        if (sent.blocked) return Status::WaitTxSpace;
    }

    while (_state == State::RawPayload) {
        const auto sent = wire::write(stream, _rawData + _pos, _rawLen - _pos);
        const size_t w = sent.count;
        if (sent.failed()) {
            _totalWritten += w;
            return Status::Closed;
        }
        if (w == 0u)
            return Status::WaitTxSpace;
        _pos += w;
        _totalWritten += w;
        if (_pos >= _rawLen) {
            reset();
            return Status::OK;
        }
        if (sent.blocked) return Status::WaitTxSpace;
    }
    return Status::OK;
}

//===============================================
// Gateway
//===============================================

Gateway::Gateway(wire::Port& s) : _stream(s) {}

void Gateway::recoverStreamRxOverFlow() noexcept {
    _rxFramer.reset();
    wire::discardRx(_stream);
    wire::clear(_stream);
    _status = Status::StreamRxError;
}

void Gateway::onStreamReadFault(wire::Status streamSt) noexcept {
    if (streamSt == wire::Status::OverFlowRX) {
        recoverStreamRxOverFlow();
        return;
    }
    if (streamSt == wire::Status::DataError) {
        _rxFramer.reset();
        wire::discardRx(_stream);
        _status = Status::StreamRxError;
    }
}

bool Gateway::pushCommand(const Command& cmd) {
    if (!_txFramer.isIdle()) {
        _status = Status::TxBusy;
        return false;
    }

    if (!cmd.serialize(_txFramer.frame)) {
        _txFramer.reset();
        _status = Status::SerializeFailed; // деталь — `cmd.getStatus()`
        return false;
    }

    if (_txFramer.frame.length == 0u) {
        _txFramer.reset();
        _status = Status::EmptyPayload;
        return false;
    }

    misc::printTxPayloadLine("TX ", _txFramer.frame);

    clearError();
    return true;
}

bool Gateway::transmit(std::uint32_t now_ms, std::uint32_t timeout_ms) noexcept {
    if (_txFramer.isIdle()) {
        _txStallTimer.stop();
        return true;
    }

    const auto writtenBefore = totalWritten();
    const TxFramer::Status txSt = _txFramer.tick(_stream);
    switch (txSt) {
    case TxFramer::Status::Closed:
        _txFramer.reset();
        wire::discardTx(_stream);
        _txStallTimer.stop();
        _status = Status::StreamTxError;
        return false;

    case TxFramer::Status::WaitTxSpace:
        if (totalWritten() != writtenBefore)
            _txStallTimer.stop();
        _txStallTimer.startOnce(now_ms, timeout_ms);
        if (_txStallTimer.timedOut(now_ms)) {
            _txFramer.reset();
            wire::discardTx(_stream);
            _txStallTimer.stop();
            _status = Status::StreamTxError;
            return false;
        }
        break;

    case TxFramer::Status::OK:
        _txStallTimer.stop();
        break;
    }

    return true;
}

void Gateway::cancelTransmit() noexcept {
    _txFramer.reset();
    _txStallTimer.stop();
    wire::discardTx(_stream);
}

void Gateway::resetReceive() noexcept {
    _rxFramer.reset();
    wire::discardRx(_stream);
    wire::clear(_stream);
}

bool Gateway::writeTransparentRaw(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr) {
        _status = Status::NullPointer;
        return false;
    }
    if (len == 0u) {
        _status = Status::EmptyPayload;
        return false;
    }
    if (!_txFramer.beginRaw(data, len)) {
        _status = Status::TxBusyRaw;
        return false;
    }
    clearError();
    return true;
}

bool Gateway::receive(Message& out, std::uint32_t now_ms, std::uint32_t timeout_ms,
    std::size_t& byteBudget) {
    const auto streamStatus = wire::status(_stream);
    if (streamStatus != wire::Status::OK) {
        onStreamReadFault(streamStatus);
        return false;
    }

    if (_rxFramer.pending() && timing::Timeout{_lastRxByteAt, timeout_ms}.timedOut(now_ms)) {
        _rxFramer.reset();
        _status = Status::RxTimeout;
        return false;
    }

    while (byteBudget != 0u && _stream.available() > 0u) {
        uint8_t byte = 0;
        const auto rx = wire::read(_stream, &byte, 1u);
        const auto count = rx.count;
        if (rx.failed()) {
            onStreamReadFault(rx.error);
            return false;
        }
        if (count == 0u)
            break;
        --byteBudget;
        _lastRxByteAt = now_ms;
        if (_rxFramer.appendByte(byte)) {
            clearError();
            TranslateMessage(_rxFramer.frame, out);
            misc::printRxLine(_rxFramer.frame, out);
            return true;
        }
        const auto error = _rxFramer.takeError();
        if (error != RxFramer::Error::None) {
            _status = error == RxFramer::Error::Overflow ? Status::RxOverflow : Status::RxMalformed;
            return false;
        }
    }
    return false;
}

} // namespace nex
