#include "nexCommands.hpp"
#include "nexDebug.hpp"
#include "nexMessages.hpp"
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <variant>

#include "nexNis.hpp"

namespace nex {

bool Command::pushBytes(TxFrame& tx, const void* src, uint16_t n) const noexcept {
    if (n == 0u)
        return true;
    if (src == nullptr)
        return fail(Status::NullPointer);
    if (static_cast<uint32_t>(tx.length) + static_cast<uint32_t>(n) > static_cast<uint32_t>(TxFrame::MAX_PAYLOAD))
        return fail(Status::TxFrameOverflow);
    std::memcpy(tx.payload + tx.length, src, n);
    tx.length = static_cast<uint16_t>(tx.length + n);
    return true;
}

bool Command::printLiteral(TxFrame& tx, const Literal& lit) const noexcept {
    if (lit.data == nullptr)
        return fail(Status::NullPointer);
    if (lit.len == 0u)
        return fail(Status::EmptyLiteral);
    return pushBytes(tx, lit.data, lit.len);
}

bool Command::printNisToken(TxFrame& tx, const char* token) const noexcept {
    if (token == nullptr)
        return fail(Status::NullPointer);
    const size_t n = std::strlen(token);
    if (n == 0u)
        return fail(Status::EmptyLiteral);
    if (n > static_cast<size_t>(UINT16_MAX))
        return fail(Status::TxFrameOverflow);
    return pushBytes(tx, token, static_cast<uint16_t>(n));
}

bool Command::printSpace(TxFrame& tx) const noexcept {
    const uint8_t sp = static_cast<uint8_t>(' ');
    return pushBytes(tx, &sp, 1u);
}

bool Command::printDot(TxFrame& tx) const noexcept {
    const uint8_t dot = static_cast<uint8_t>('.');
    return pushBytes(tx, &dot, 1u);
}

bool Command::printComma(TxFrame& tx) const noexcept {
    const uint8_t comma = static_cast<uint8_t>(',');
    return pushBytes(tx, &comma, 1u);
}

bool Command::printQuotedString(TxFrame& tx, const char* text) const noexcept {
    return printQuotedString(tx, text, text != nullptr ? static_cast<std::size_t>(-1) : 0u);
}

bool Command::printQuotedString(TxFrame& tx, const char* text, const std::size_t len) const noexcept {
    const uint8_t dq = static_cast<uint8_t>('"');
    if (!pushBytes(tx, &dq, 1u))
        return false;
    if (text == nullptr || len == 0u)
        return pushBytes(tx, &dq, 1u);

    const bool cstr = (len == static_cast<std::size_t>(-1));
    for (std::size_t i = 0u;; ++i) {
        if (!cstr && i >= len)
            break;
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (cstr && c == 0u)
            break;
        if (!cstr && c == 0u)
            continue;
        if (c == Physical::TERM_BYTE) {
            const uint8_t repl = static_cast<uint8_t>('?');
            if (!pushBytes(tx, &repl, 1u))
                return false;
            continue;
        }
        if (c == static_cast<unsigned char>('"')) {
            static const char esc[] = "\\\"";
            if (!pushBytes(tx, esc, 2u))
                return false;
        } else if (c == static_cast<unsigned char>('\\')) {
            static const char esc[] = "\\\\";
            if (!pushBytes(tx, esc, 2u))
                return false;
        } else if (c == static_cast<unsigned char>('\r')) {
            static const char esc[] = "\\r";
            if (!pushBytes(tx, esc, 2u))
                return false;
        } else if (!pushBytes(tx, &c, 1u)) {
            return false;
        }
    }
    return pushBytes(tx, &dq, 1u);
}

bool Command::printUint32(TxFrame& tx, uint32_t value) const noexcept {
    uint8_t digits[10];
    uint8_t n = 0;
    if (value == 0u) {
        digits[0] = static_cast<uint8_t>('0');
        n = 1u;
    } else {
        uint8_t rev[10];
        uint8_t r = 0;
        while (value > 0u && r < sizeof(rev)) {
            rev[r++] = static_cast<uint8_t>('0' + (value % 10u));
            value /= 10u;
        }
        for (uint8_t i = 0; i < r; ++i)
            digits[i] = rev[r - 1u - i];
        n = r;
    }
    return pushBytes(tx, digits, n);
}

bool Command::printInt32(TxFrame& tx, int32_t value) const noexcept {
    if (value >= 0)
        return printUint32(tx, static_cast<uint32_t>(value));
    const uint8_t minus = static_cast<uint8_t>('-');
    if (!pushBytes(tx, &minus, 1u))
        return false;
    uint32_t u = static_cast<uint32_t>(value);
    u = ~u + 1u;
    return printUint32(tx, u);
}

bool Command::printOperation(TxFrame& tx, Op op) const noexcept {
    switch (op) {
    case Op::Assign:
        return pushBytes(tx, "=", 1u);
    case Op::Add:
        return pushBytes(tx, "+=", 2u);
    case Op::Sub:
        return pushBytes(tx, "-=", 2u);
    case Op::Mul:
        return pushBytes(tx, "*=", 2u);
    case Op::Div:
        return pushBytes(tx, "/=", 2u);
    case Op::Mod:
        return pushBytes(tx, "%=", 2u);
    }
    return pushBytes(tx, "=", 1u);
}

bool Command::printCompLexeme(TxFrame& tx, const CompRef& c) const noexcept {
    if (c.page.len != 0u) {
        if (!printLiteral(tx, c.page) || !printDot(tx))
            return false;
    }
    return printLiteral(tx, c.name);
}

bool Command::printAttrLexeme(TxFrame& tx, const AttrRef& t) const noexcept {
    if (t.attr.len == 0u)
        return fail(Status::EmptyAttribute);
    const bool hasComp = (t.comp.page.len != 0u) || (t.comp.name.len != 0u);
    if (!hasComp)
        return printLiteral(tx, t.attr);
    return printCompLexeme(tx, t.comp) && printDot(tx) && printLiteral(tx, t.attr);
}

bool Command::printColorConst(TxFrame& tx, WireColor::std c) const noexcept {
    const char* lex = nullptr;
    switch (c) {
    case WireColor::std::Black: lex = "BLACK"; break;
    case WireColor::std::White: lex = "WHITE"; break;
    case WireColor::std::Red: lex = "RED"; break;
    case WireColor::std::Green: lex = "GREEN"; break;
    case WireColor::std::Blue: lex = "BLUE"; break;
    case WireColor::std::Yellow: lex = "YELLOW"; break;
    case WireColor::std::Gray: lex = "GRAY"; break;
    case WireColor::std::Cyan: lex = "CYAN"; break;
    case WireColor::std::Magenta: lex = "MAGENTA"; break;
    case WireColor::std::Orange: lex = "ORANGE"; break;
    case WireColor::std::Purple: lex = "PURPLE"; break;
    case WireColor::std::Navy: lex = "NAVY"; break;
    case WireColor::std::Maroon: lex = "MAROON"; break;
    case WireColor::std::Silver: lex = "SILVER"; break;
    case WireColor::std::Olive: lex = "OLIVE"; break;
    case WireColor::std::Teal: lex = "TEAL"; break;
    default:
        return fail(Status::InvalidColor);
    }
    return printNisToken(tx, lex);
}

namespace misc {

void printTxPayloadLine(const char* label, const TxFrame& tx) noexcept {
    if (label != nullptr)
        NEX_DBG_TRACE_TX("%s", label);
    NEX_DBG_TRACE_TX("[%u] \"", static_cast<unsigned>(tx.length));
    for (uint16_t i = 0u; i < tx.length; ++i) {
        const uint8_t b = tx.payload[i];
        if (b >= 0x20u && b < 0x7Fu)
            NEX_DBG_TRACE_TX("%c", static_cast<char>(b));
        else
            NEX_DBG_TRACE_TX("\\x%02X", static_cast<unsigned>(b));
    }
    NEX_DBG_TRACE_TX("\" + 0xFF 0xFF 0xFF\n");
}

void printRxLine(const RxFrame& wire, const Message& parsed) noexcept {
    NEX_DBG_TRACE_RX_WIRE("RX wire hdr=0x%02X len=%u", static_cast<unsigned>(wire.header),
        static_cast<unsigned>(wire.length));
    const uint16_t n = msg::payloadSize(wire.length);
    if (n > 0u) {
        NEX_DBG_TRACE_RX_WIRE(" [");
        for (uint16_t i = 0u; i < n; ++i)
            NEX_DBG_TRACE_RX_WIRE("%s0x%02X", (i != 0u) ? " " : "",
                static_cast<unsigned>(wire.payload[i]));
        NEX_DBG_TRACE_RX_WIRE("]\n");
    } else {
        NEX_DBG_TRACE_RX_WIRE("\n");
    }

    std::visit([](auto&& m) {
        using T = std::decay_t<decltype(m)>;
        if constexpr (std::is_same_v<T, msg::Status>) {
            NEX_DBG_TRACE_RX("RX msg Status %s (0x%02X)", cstr(m.status),
                static_cast<unsigned>(static_cast<uint8_t>(m.status)));
            if (m.tag_1 != 0u || m.tag_2 != 0u)
                NEX_DBG_TRACE_RX(" tag1=%u tag2=%u", static_cast<unsigned>(m.tag_1),
                    static_cast<unsigned>(m.tag_2));
        } else if constexpr (std::is_same_v<T, msg::getNumeric>) {
            NEX_DBG_TRACE_RX("RX msg getNumeric %ld", static_cast<long>(m.value));
        } else if constexpr (std::is_same_v<T, msg::getString>) {
            NEX_DBG_TRACE_RX("RX msg getString len=%u \"", static_cast<unsigned>(m.length));
            for (uint16_t i = 0u; i < m.length; ++i) {
                const uint8_t b = static_cast<uint8_t>(m.chars[i]);
                if (b >= 0x20u && b < 0x7Fu)
                    NEX_DBG_TRACE_RX("%c", static_cast<char>(b));
                else
                    NEX_DBG_TRACE_RX("\\x%02X", static_cast<unsigned>(b));
            }
            NEX_DBG_TRACE_RX("\"");
        } else if constexpr (std::is_same_v<T, msg::evTouch>) {
            NEX_DBG_TRACE_RX("RX msg evTouch page=%u comp=%u %s", static_cast<unsigned>(m.route.page),
                static_cast<unsigned>(m.route.comp),
                m.state == TouchState::LongPress ? "LongPress" :
                m.state == TouchState::Press ? "Press" : "Release");
        } else if constexpr (std::is_same_v<T, msg::evTouchXY>) {
            NEX_DBG_TRACE_RX("RX msg evTouchXY mode=0x%02X x=%u y=%u %s",
                static_cast<unsigned>(static_cast<uint8_t>(m.mode)), static_cast<unsigned>(m.pos.x),
                static_cast<unsigned>(m.pos.y), m.state == TouchState::Press ? "Press" : "Release");
        } else if constexpr (std::is_same_v<T, msg::evPage>) {
            NEX_DBG_TRACE_RX("RX msg evPage page=%u", static_cast<unsigned>(m.page));
        } else if constexpr (std::is_same_v<T, msg::evSystem>) {
            NEX_DBG_TRACE_RX("RX msg evSystem code=0x%02X", static_cast<unsigned>(static_cast<uint8_t>(m.code)));
        } else if constexpr (std::is_same_v<T, msg::evTransparent>) {
            NEX_DBG_TRACE_RX("RX msg evTransparent code=0x%02X", static_cast<unsigned>(static_cast<uint8_t>(m.code)));
        } else if constexpr (std::is_same_v<T, msg::evUser>) {
            NEX_DBG_TRACE_RX("RX msg evUser len=%u", static_cast<unsigned>(m.length));
        } else if constexpr (std::is_same_v<T, msg::evUserComp>) {
            NEX_DBG_TRACE_RX("RX msg evUserComp page=%u comp=%u len=%u",
                static_cast<unsigned>(m.route.page), static_cast<unsigned>(m.route.comp),
                static_cast<unsigned>(m.length));
        } else if constexpr (std::is_same_v<T, msg::evMsgBox>) {
            NEX_DBG_TRACE_RX("RX msg evMsgBox page=%u comp=%u tag=%u action=%u",
                static_cast<unsigned>(m.route.page), static_cast<unsigned>(m.route.comp),
                static_cast<unsigned>(m.tag), static_cast<unsigned>(static_cast<uint8_t>(m.action)));
        }
    }, parsed);
    NEX_DBG_TRACE_RX("\n");
}

} // namespace misc

namespace cmd {
namespace assign {

bool Text::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printAttrLexeme(tx, _target))
        return false;
    const Command::Op numOp = (_op == Op::Append) ? Command::Op::Add : Command::Op::Assign;
    if (!printOperation(tx, numOp))
        return false;
    return printQuotedString(tx, _text, _len);
}

bool TextSubtract::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printAttrLexeme(tx, _target))
        return false;
    if (!printOperation(tx, Command::Op::Sub))
        return false;
    return printUint32(tx, _n);
}

bool Numeric::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printAttrLexeme(tx, _target))
        return false;
    if (!printOperation(tx, _op))
        return false;
    return printInt32(tx, _value);
}

} // namespace assign


// --- NIS §3 operational ---

bool System::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    switch (_kind) {
    case Kind::TouchJ:
        return printLiteral(tx, nis::verb::touch_j);
    case Kind::Restart:
        return printLiteral(tx, nis::verb::rest);
    default:
        return fail(Status::UnknownKind);
    }
}

bool Page::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    switch (_kind) {
    case Kind::SendMe:
        return printLiteral(tx, nis::verb::sendme);
    case Kind::Switch:
        if (!printLiteral(tx, nis::verb::page) || !printSpace(tx))
            return false;
        return printUint32(tx, _pageId);
    case Kind::SwitchByName:
        if (!printLiteral(tx, nis::verb::page) || !printSpace(tx))
            return false;
        return _pageName != nullptr && printLiteral(tx, *_pageName);
    case Kind::Refresh:
        if (!printLiteral(tx, nis::verb::ref) || !printSpace(tx))
            return false;
        return printUint32(tx, 0u);
    default:
        return fail(Status::UnknownKind);
    }
}

bool Get::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::get) || !printSpace(tx))
        return false;
    return printAttrLexeme(tx, _operand);
}

bool Component::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_kind == Kind::Click && _arg.arg01 > 1u)
        return fail(Status::InvalidFields);
    const CompRef target{_page, _comp};
    if (_kind == Kind::Refresh) {
        if (!printLiteral(tx, nis::verb::ref) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, target);
    }

    if (_kind == Kind::Setlayer) {
        if (!printLiteral(tx, nis::verb::setlayer) || !printSpace(tx))
            return false;
        if (_arg.above == nullptr)
            return fail(Status::NullPointer);
        return printCompLexeme(tx, target) && printComma(tx)
            && printLiteral(tx, *_arg.above);
    }

    if (_kind == Kind::Visible) {
        if (!printLiteral(tx, nis::verb::vis) || !printSpace(tx))
            return false;
    } else if (_kind == Kind::TouchSwitch) {
        if (!printLiteral(tx, nis::verb::tsw) || !printSpace(tx))
            return false;
    } else {
        if (!printLiteral(tx, nis::verb::click) || !printSpace(tx))
            return false;
    }
    return printCompLexeme(tx, target) && printComma(tx) && printUint32(tx, _arg.arg01);
}

bool WaveForm::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_kind == Kind::RefreshStart)
        return printLiteral(tx, nis::verb::ref_star);

    if (_kind == Kind::RefreshStop)
        return printLiteral(tx, nis::verb::ref_stop);

    if (_kind == Kind::Add) {
        if (!printLiteral(tx, nis::verb::add) || !printSpace(tx))
            return false;
        return printUint32(tx, _waveformId) && printComma(tx) && printUint32(tx, _arg1)
            && printComma(tx) && printUint32(tx, _arg2);
    }

    if (_kind == Kind::AddT) {
        if (!printLiteral(tx, nis::verb::addt) || !printSpace(tx))
            return false;
        return printUint32(tx, _waveformId) && printComma(tx) && printUint32(tx, _arg1)
            && printComma(tx) && printUint32(tx, _arg2);
    }

    if (!printLiteral(tx, nis::verb::cle) || !printSpace(tx))
        return false;
    return printUint32(tx, _waveformId) && printComma(tx) && printUint32(tx, _arg1);
}

bool Eeprom::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!_transparent) {
        if (_u.target == nullptr)
            return fail(Status::NullPointer);
        if (_op == Op::Write) {
            if (!printLiteral(tx, nis::verb::wepo) || !printSpace(tx))
                return false;
        } else {
            if (!printLiteral(tx, nis::verb::repo) || !printSpace(tx))
                return false;
        }
        return printAttrLexeme(tx, *_u.target) && printComma(tx) && printUint32(tx, _addr);
    }

    if (_u.byteCount == 0u)
        return fail(Status::InvalidFields);
    if (_op == Op::Write) {
        if (!printLiteral(tx, nis::verb::wept) || !printSpace(tx))
            return false;
    } else {
        if (!printLiteral(tx, nis::verb::rept) || !printSpace(tx))
            return false;
    }
    return printUint32(tx, _addr) && printComma(tx) && printUint32(tx, _u.byteCount);
}

bool Cfgpio::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::cfgpio) || !printSpace(tx))
        return false;
    return printUint32(tx, _pin) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_mode))
        && printComma(tx) && printCompLexeme(tx, _bindComp);
}

bool Move::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::move) || !printSpace(tx))
        return false;
    return printCompLexeme(tx, _comp) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_from.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_from.y)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_to.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_to.y)) && printComma(tx)
        && printUint32(tx, _priority) && printComma(tx) && printUint32(tx, _timeMs);
}

bool Play::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::play) || !printSpace(tx))
        return false;
    return printUint32(tx, _channel) && printComma(tx) && printUint32(tx, _resourceId)
        && printComma(tx) && printUint32(tx, _loop01);
}

bool File::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_pathQuoted == nullptr)
        return fail(Status::NullPointer);

    if (_op == Op::Delete) {
        if (!printLiteral(tx, nis::verb::delfile) || !printSpace(tx))
            return false;
        const size_t n = std::strlen(_pathQuoted);
        if (n == 0u)
            return fail(Status::EmptyLiteral);
        if (n > static_cast<size_t>(UINT16_MAX))
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n));
    }

    if (_op == Op::Rename) {
        if (_ref.pathTo == nullptr)
            return fail(Status::NullPointer);
        if (!printLiteral(tx, nis::verb::refile) || !printSpace(tx))
            return false;
        const size_t na = std::strlen(_pathQuoted);
        const size_t nb = std::strlen(_ref.pathTo);
        if (na == 0u || nb == 0u)
            return fail(Status::EmptyLiteral);
        if (na > UINT16_MAX || nb > UINT16_MAX)
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(na)) && printComma(tx)
            && pushBytes(tx, _ref.pathTo, static_cast<uint16_t>(nb));
    }

    if (_op == Op::Create) {
        if (!printLiteral(tx, nis::verb::newfile) || !printSpace(tx))
            return false;
        const size_t n = std::strlen(_pathQuoted);
        if (n == 0u)
            return fail(Status::EmptyLiteral);
        if (n > static_cast<size_t>(UINT16_MAX))
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n)) && printComma(tx)
            && printUint32(tx, _num.size);
    }

    if (_op == Op::Read || _op == Op::WriteT) {
        const auto length = std::strlen(_pathQuoted);
        if (length < 3 || _pathQuoted[0] != '"' || _pathQuoted[length - 1] != '"'
            || std::strstr(_pathQuoted, "\xff\xff\xff") != nullptr
            || std::strchr(_pathQuoted + 1, '"') != _pathQuoted + length - 1)
            return fail(Status::InvalidFields);
    }
    if (_op == Op::Read) {
        if (!printLiteral(tx, nis::verb::rdfile) || !printSpace(tx))
            return false;
        const size_t n = std::strlen(_pathQuoted);
        if (n == 0u)
            return fail(Status::EmptyLiteral);
        if (n > static_cast<size_t>(UINT16_MAX))
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n)) && printComma(tx)
            && printUint32(tx, _num.read.offset) && printComma(tx)
            && printUint32(tx, _num.read.count) && printComma(tx)
            && printUint32(tx, _num.read.crcOption);
    }

    if (_op == Op::WriteT) {
        if (!printLiteral(tx, nis::verb::twfile) || !printSpace(tx))
            return false;
        const size_t np = std::strlen(_pathQuoted);
        if (np == 0u)
            return fail(Status::EmptyLiteral);
        if (np > static_cast<size_t>(UINT16_MAX))
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(np)) && printComma(tx)
            && printUint32(tx, _num.size);
    }

    if (_op != Op::Find)
        return fail(Status::UnknownKind);
    if (_ref.dstNum == nullptr)
        return fail(Status::NullPointer);
    if (!printLiteral(tx, nis::verb::findfile) || !printSpace(tx))
        return false;
    const size_t n = std::strlen(_pathQuoted);
    if (n == 0u)
        return fail(Status::EmptyLiteral);
    if (n > static_cast<size_t>(UINT16_MAX))
        return fail(Status::TxFrameOverflow);
    return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n)) && printComma(tx)
        && printAttrLexeme(tx, *_ref.dstNum);
}

bool Directory::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_pathQuoted == nullptr)
        return fail(Status::NullPointer);

    if (_op == Op::Delete || _op == Op::Create) {
        if (_op == Op::Delete) {
            if (!printLiteral(tx, nis::verb::deldir) || !printSpace(tx))
                return false;
        } else {
            if (!printLiteral(tx, nis::verb::newdir) || !printSpace(tx))
                return false;
        }
        const size_t n = std::strlen(_pathQuoted);
        if (n == 0u)
            return fail(Status::EmptyLiteral);
        if (n > static_cast<size_t>(UINT16_MAX))
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n));
    }

    if (_op == Op::Rename) {
        if (_ref.pathTo == nullptr)
            return fail(Status::NullPointer);
        if (!printLiteral(tx, nis::verb::redir) || !printSpace(tx))
            return false;
        const size_t na = std::strlen(_pathQuoted);
        const size_t nb = std::strlen(_ref.pathTo);
        if (na == 0u || nb == 0u)
            return fail(Status::EmptyLiteral);
        if (na > UINT16_MAX || nb > UINT16_MAX)
            return fail(Status::TxFrameOverflow);
        return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(na)) && printComma(tx)
            && pushBytes(tx, _ref.pathTo, static_cast<uint16_t>(nb));
    }

    if (_op != Op::Find)
        return fail(Status::UnknownKind);
    if (_ref.dstNum == nullptr)
        return fail(Status::NullPointer);
    if (!printLiteral(tx, nis::verb::finddir) || !printSpace(tx))
        return false;
    const size_t n = std::strlen(_pathQuoted);
    if (n == 0u)
        return fail(Status::EmptyLiteral);
    if (n > static_cast<size_t>(UINT16_MAX))
        return fail(Status::TxFrameOverflow);
    return pushBytes(tx, _pathQuoted, static_cast<uint16_t>(n)) && printComma(tx)
        && printAttrLexeme(tx, *_ref.dstNum);
}

bool FileStream::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;

    if (_kind == Kind::Close) {
        if (!printLiteral(tx, nis::verb::close) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, _comp);
    }

    if (_kind == Kind::Read) {
        if (!printLiteral(tx, nis::verb::read) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, _comp) && printComma(tx) && printUint32(tx, _u.n.arg1)
            && printComma(tx) && printUint32(tx, _u.n.arg2);
    }

    if (_kind == Kind::Write) {
        if (!printLiteral(tx, nis::verb::write) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, _comp) && printComma(tx) && printUint32(tx, _u.n.arg1);
    }

    if (_u.path == nullptr)
        return fail(Status::NullPointer);

    if (_kind == Kind::Open) {
        if (!printLiteral(tx, nis::verb::open) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, _comp) && printComma(tx) && printQuotedString(tx, _u.path);
    }

    if (_kind == Kind::Find) {
        if (!printLiteral(tx, nis::verb::find) || !printSpace(tx))
            return false;
        return printCompLexeme(tx, _comp) && printComma(tx) && printQuotedString(tx, _u.path);
    }

    return fail(Status::UnknownKind);
}

namespace gui {

bool ClearScreen::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::cls) || !printSpace(tx))
        return false;
    return printUint32(tx, static_cast<uint32_t>(_color.raw));
}

bool Picture::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::pic) || !printSpace(tx))
        return false;
    return printInt32(tx, static_cast<int32_t>(_at.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_at.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_pictureId));
}

bool PictureCrop::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_mode == Mode::InPlace) {
        if (_region.size.isEmpty())
            return fail(Status::InvalidGeometry);
        if (!printLiteral(tx, nis::verb::picq) || !printSpace(tx))
            return false;
        return printInt32(tx, static_cast<int32_t>(_region.ul.x)) && printComma(tx)
            && printInt32(tx, static_cast<int32_t>(_region.ul.y)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(_region.size.w)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(_region.size.h)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(_pictureId));
    }

    if (_region.size.isEmpty())
        return fail(Status::InvalidGeometry);

    if (!printLiteral(tx, nis::verb::xpic) || !printSpace(tx))
        return false;
    return printInt32(tx, static_cast<int32_t>(_dst.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_dst.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_region.size.w)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_region.size.h)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_region.ul.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_region.ul.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_pictureId));
}

bool TextInRegion::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::xstr) || !printSpace(tx))
        return false;
    if (_region.size.isEmpty())
        return fail(Status::InvalidGeometry);
    if (_contentToken == nullptr)
        return fail(Status::NullPointer);
    return printInt32(tx, static_cast<int32_t>(_region.ul.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_region.ul.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_region.size.w)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_region.size.h))
        && printComma(tx) && printUint32(tx, _fontId) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_fg.raw)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_bg.raw)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(static_cast<uint8_t>(_hAlign))) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(static_cast<uint8_t>(_vAlign)))
        && printComma(tx) && printUint32(tx, static_cast<uint32_t>(static_cast<uint8_t>(_fill)))
        && printComma(tx) && printQuotedString(tx, _contentToken);
}

bool Rect::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_region.size.isEmpty())
        return fail(Status::InvalidGeometry);
    const int32_t w = static_cast<int32_t>(_region.size.w);
    const int32_t h = static_cast<int32_t>(_region.size.h);

    const WirePoint lr = _region.lowerRight();
    if (_mode == Mode::Fill) {
        if (!printLiteral(tx, nis::verb::fill) || !printSpace(tx))
            return false;
        return printInt32(tx, static_cast<int32_t>(_region.ul.x)) && printComma(tx)
            && printInt32(tx, static_cast<int32_t>(_region.ul.y)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(w)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(h)) && printComma(tx)
            && printUint32(tx, static_cast<uint32_t>(_color.raw));
    }
    if (!printLiteral(tx, nis::verb::draw) || !printSpace(tx))
        return false;
    return printInt32(tx, static_cast<int32_t>(_region.ul.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_region.ul.y)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(lr.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(lr.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_color.raw));
}

bool Line::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (!printLiteral(tx, nis::verb::line) || !printSpace(tx))
        return false;
    return printInt32(tx, static_cast<int32_t>(_from.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_from.y)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_to.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_to.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_color.raw));
}

bool Circle::serialize(TxFrame& tx) const noexcept {
    _status = Status::OK;
    if (_kind == Kind::Filled) {
        if (!printLiteral(tx, nis::verb::cirs) || !printSpace(tx))
            return false;
    } else {
        if (!printLiteral(tx, nis::verb::cir) || !printSpace(tx))
            return false;
    }
    return printInt32(tx, static_cast<int32_t>(_center.x)) && printComma(tx)
        && printInt32(tx, static_cast<int32_t>(_center.y)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_radius)) && printComma(tx)
        && printUint32(tx, static_cast<uint32_t>(_color.raw));
}

} // namespace gui

} // namespace cmd

bool EmptyCommand::serialize(TxFrame& tx) const noexcept {
    tx.length = 0u;
    return true;
}

bool EmptyCommand::emplaceIn(void* storage, std::size_t maxBytes, std::size_t maxAlign) const noexcept {
    (void)storage;
    (void)maxBytes;
    (void)maxAlign;
    return fail(Status::InvalidFields);
}

void EmptyCommand::destroyIn(void* storage) const noexcept {
    (void)storage;
}

const EmptyCommand& kEmptyCommand() noexcept {
    static const EmptyCommand instance{};
    return instance;
}

} // namespace nex
