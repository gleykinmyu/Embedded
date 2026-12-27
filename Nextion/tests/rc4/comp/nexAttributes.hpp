#pragma once

#include "nexComponentBase.hpp"
#include "../app/nexApplication.hpp"
#include "core/nexAttrLexemes.hpp"

#include <cstdint>
#include <cstring>

/**
 * Поля атрибутов виджетов: `attr::Num`, `attr::String`, зеркала и `get`/`assign`.
 * Категории в листьях: `user` (поле) vs `mcu` (`setPeriod`, …).
 */

namespace nex {

namespace attr_detail {

[[nodiscard]] inline bool needPagePrefix(const Component& parent) noexcept
{
    return parent.global && !parent.page.isCurrent();
}

[[nodiscard]] inline CompRef makeCompRef(const Component& parent) noexcept
{
    const Literal& page = needPagePrefix(parent) ? parent.page.name : kEmptyLiteral;
    return CompRef{page, parent.name};
}

[[nodiscard]] inline AttrRef makeTarget(const Component& parent, attr::Id id) noexcept
{
    return AttrRef{makeCompRef(parent), attr::literal(id)};
}

inline bool enqueueCmd(const Component& parent, attr::Id id, const Command& cmd,
                       Transaction::Kind kind, msg::Status::Mask awaiting) noexcept
{
    return parent.page.app.enqueue(Transaction{cmd, parent.page.ID, parent.id(),
        static_cast<uint8_t>(id), kind, awaiting});
}

/** MCU: `assign` числового атрибута без зеркала (только исходящая команда). */
template<typename T>
inline void assignNumeric(const Component& parent, attr::Id id, T value) noexcept
{
    if (!parent.canAccess()) {
        return;
    }
    enqueueCmd(parent, id, cmd::assign::Numeric(makeTarget(parent, id), wire::toWire(value)),
        Transaction::Kind::Command, msg::kAwaitingNone);
}

/** MCU: `assign` строкового атрибута без зеркала (только исходящая команда). */
inline bool assignText(const Component& parent, attr::Id id, const char* text) noexcept
{
    if (!parent.canAccess()) {
        return false;
    }
    const char* const p = text != nullptr ? text : "";
    return enqueueCmd(parent, id, cmd::assign::Text(makeTarget(parent, id), p, cmd::assign::Text::Op::Assign),
        Transaction::Kind::Command, msg::kAwaitingNone);
}

/** MCU: `append` строкового атрибута без зеркала (NIS `+=`, только исходящая команда). */
inline void appendText(const Component& parent, attr::Id id, const char* text) noexcept
{
    if (text == nullptr || *text == '\0' || !parent.canAccess()) {
        return;
    }
    enqueueCmd(parent, id, cmd::assign::Text(makeTarget(parent, id), text, cmd::assign::Text::Op::Append),
        Transaction::Kind::Command, msg::kAwaitingNone);
}

inline bool appendText(const Component& parent, attr::Id id, const char* text, std::size_t len) noexcept
{
    if (text == nullptr || len == 0u || !parent.canAccess()) {
        return false;
    }
    return enqueueCmd(parent, id,
        cmd::assign::Text(makeTarget(parent, id), text, len, cmd::assign::Text::Op::Append),
        Transaction::Kind::Command, msg::kAwaitingNone);
}

template<class Message, class Attr>
bool applyTaggedValue(const Message& response, uint8_t tag, Attr& attribute) noexcept {
    if (tag != attribute.tag())
        return false;
    attribute.applyResponse(response);
    return true;
}

} // namespace attr_detail

/**
 * Атрибуты NIS, привязанные к `Component`: `attr::Num`, `attr::NumRO`, `attr::String`, `attr::StringRO`.
 *
 * У каждого поля виджета — комментарий категории:
 * - `user` — публичное поле `attr::Num` / `attr::String` (касание, ползунок, ввод с клавиатуры).
 * - `mcu` (числовой) — метод `set<Role>()` / `enable…()` / `disable…()` через `assignNumeric` (без зеркала).
 *   Имена по смыслу UI, не NIS (`setPeriod`, `font.setTextColor`, не `setTim` / `setPco`).
 *   `attr::String` и `attr::NumRO` — поля; `x`, `y` — поля `attr::Num`.
 */
namespace attr {

/** Идентификатор атрибута NIS (`txt`, `val`, …) и ссылка на родительский `Component`. */
class Base {
public:
    const Id id;

    constexpr explicit Base(const Component& parent, Id id) noexcept
        : id(id)
        , _parent(parent)
    {}

    Base(const Base&) = delete;
    Base& operator=(const Base&) = delete;
    Base(Base&&) = delete;
    Base& operator=(Base&&) = delete;

    virtual ~Base() = default;

    [[nodiscard]] constexpr const Literal& name() const noexcept { return literal(id); }
    [[nodiscard]] constexpr operator const Literal&() const noexcept { return name(); }
    [[nodiscard]] constexpr uint8_t tag() const noexcept { return static_cast<uint8_t>(id); }

protected:
    const Component& _parent;

    [[nodiscard]] detail::AttributeRead describeRead(detail::ReadKind kind, const MirrorWrite* mirror = nullptr) const noexcept {
        return {attr_detail::makeTarget(_parent, id), {_parent.page.ID, _parent.id()},
            tag(), kind, _parent.page.app, &_parent, mirror};
    }

    bool enqueueMirrored(const Command& command, MirrorWrite& mirror) const noexcept {
        Transaction tx{command, {_parent.page.ID, _parent.id()}, tag(),
            Transaction::Kind::Command, msg::kAwaitingNone};
        tx.bindMirror(mirror);
        tx.revision = ++mirror.revision;
        const bool accepted = _parent.canAccess() && _parent.page.app.enqueue(tx);
        mirror.state = accepted ? MirrorState::Pending : MirrorState::Invalid;
        return accepted;
    }

    [[nodiscard]] bool releaseMirrorBuffer(MirrorWrite& mirror) const noexcept;

    void pushCmdAssignText(const char* text, cmd::assign::Text::Op op) const noexcept;
    void pushCmdAssignTextSubtract(uint32_t n) const noexcept;

    void enqueueTransaction(const Command& cmd, Transaction::Kind kind = Transaction::Kind::Command,
        msg::Status::Mask awaiting_status = msg::kAwaitingAllPanel) const noexcept {
        _parent.page.app.enqueue(
            Transaction{cmd, _parent.page.ID, _parent.id(), tag(), kind, awaiting_status});
    }
};

/** Числовой атрибут: зеркало в MCU, `operator=` → `cmd::assign::Numeric`, `get()` → `applyResponse`. */
template<typename T>
class Num : public Base {
public:
    static_assert(
        wire::is_attr_numeric_v<T>,
        "nex::attr::Num<T>: T — bool, целое 8/16/32 бит, nex::WireColor или enum class : uint8_t");

    constexpr explicit Num(const Component& parent, Id id) noexcept
        : Base(parent, id)
        , _val{}
    {}

    [[nodiscard]] constexpr operator T() const noexcept { return _val; }

    [[nodiscard]] MirrorState mirrorState() const noexcept { return mirror_.state; }

    void applyValue(T value) noexcept {
        if (mirror_.state == MirrorState::Pending)
            return;
        _val = value;
        mirror_.state = MirrorState::Confirmed;
    }
    void applyResponse(const msg::getNumeric& response) noexcept {
        applyValue(wire::fromWire<T>(response.value));
    }

    Num& operator=(const T& v) noexcept {
        if (enqueueMirrored(cmd::assign::Numeric(attr_detail::makeTarget(_parent, id),
                            wire::toWire(v)), mirror_))
            _val = v;
        return *this;
    }

    [[nodiscard]] detail::AttributeRead readRequest() const noexcept {
        return describeRead(detail::ReadKind::Numeric, &mirror_);
    }

    Num(const Num&) = delete;
    Num& operator=(const Num&) = delete;
    Num(Num&&) = delete;
    Num& operator=(Num&&) = delete;

private:
    T _val{};
    MirrorWrite mirror_;
};

/** Числовой атрибут RO в NIS: зеркало и `get()`, без `operator=`. */
template<typename T>
class NumRO : public Base {
public:
    static_assert(
        wire::is_attr_numeric_v<T>,
        "nex::attr::NumRO<T>: T — bool, целое 8/16/32 бит, nex::WireColor или enum class : uint8_t");

    constexpr explicit NumRO(const Component& parent, Id id) noexcept
        : Base(parent, id)
        , _val{}
    {}

    [[nodiscard]] constexpr operator T() const noexcept { return _val; }

    [[nodiscard]] MirrorState mirrorState() const noexcept { return mirror_.state; }

    void applyValue(T value) noexcept {
        if (mirror_.state == MirrorState::Pending)
            return;
        _val = value;
        mirror_.state = MirrorState::Confirmed;
    }
    void applyResponse(const msg::getNumeric& response) noexcept {
        applyValue(wire::fromWire<T>(response.value));
    }

    [[nodiscard]] detail::AttributeRead readRequest() const noexcept {
        return describeRead(detail::ReadKind::Numeric, &mirror_);
    }

    NumRO(const NumRO&) = delete;
    NumRO& operator=(const NumRO&) = delete;
    NumRO(NumRO&&) = delete;
    NumRO& operator=(NumRO&&) = delete;

private:
    T _val{};
    MirrorWrite mirror_;
};

/**
 * Строковый атрибут (`MaxL > 0`): зеркало `buf[MaxL]`, `set` / `subtract`, `get()`.
 * Для `MaxL == 0` — `attr::String<0>`: без локального зеркала.
 */
template<uint16_t MaxL>
class String : public Base {
    static_assert(MaxL > 0u, "nex::attr::String<MaxL>: для MaxL > 0; для MaxL == 0 — attr::String<0>");

public:
    static constexpr uint16_t maxl = MaxL;

    char buf[MaxL]{};

    constexpr explicit String(const Component& parent, Id id) noexcept
        : Base(parent, id)
    {}

    [[nodiscard]] const char* operator*() const noexcept { return buf; }
    [[nodiscard]] char* operator*() noexcept { return buf; }

    [[nodiscard]] operator const char*() const noexcept { return buf; }


    [[nodiscard]] MirrorState mirrorState() const noexcept { return mirror_.state; }

    void set(const char* text) noexcept {
        if (!releaseMirrorBuffer(mirror_) || !_parent.canAccess())
            return;
        if (text == nullptr)
            text = "";
        std::size_t len = 0;
        while (len < MaxL - 1u && text[len] != '\0')
            ++len;
        if (enqueueMirrored(cmd::assign::Text(attr_detail::makeTarget(_parent, id), buf,
                            len, cmd::assign::Text::Op::Assign), mirror_)) {
            std::memmove(buf, text, len);
            buf[len] = '\0';
        }
    }

    void clear() noexcept { set(""); }

    void subtract(uint32_t n) noexcept {
        if (n == 0u || !releaseMirrorBuffer(mirror_))
            return;
        if (enqueueMirrored(cmd::assign::TextSubtract(attr_detail::makeTarget(_parent, id), n), mirror_)) {
            const auto len = std::strlen(buf);
            buf[len > n ? len - n : 0u] = '\0';
        }
    }

    void applyValue(const char* value, std::size_t length) noexcept {
        if (mirror_.state == MirrorState::Pending || value == nullptr)
            return;
        const auto copied = std::min(length, static_cast<std::size_t>(MaxL - 1u));
        std::memmove(buf, value, copied);
        buf[copied] = '\0';
        mirror_.state = copied == length ? MirrorState::Confirmed : MirrorState::Invalid;
    }
    void applyResponse(const msg::getString& response) noexcept {
        applyValue(response.chars, response.length);
    }

    [[nodiscard]] detail::AttributeRead readRequest() const noexcept {
        return describeRead(detail::ReadKind::Text, &mirror_);
    }

    String(const String&) = delete;
    String& operator=(const String&) = delete;
    String(String&&) = delete;
    String& operator=(String&&) = delete;

private:
    MirrorWrite mirror_;
};

/** Строковый атрибут RO в NIS: зеркало `buf[MaxL]`, только `get()`. */
template<uint16_t MaxL>
class StringRO : public Base {
    static_assert(MaxL > 0u, "nex::attr::StringRO<MaxL>: MaxL должен быть > 0");

public:
    static constexpr uint16_t maxl = MaxL;

    char buf[MaxL]{};

    constexpr explicit StringRO(const Component& parent, Id id) noexcept
        : Base(parent, id)
    {}

    [[nodiscard]] const char* operator*() const noexcept { return buf; }

    [[nodiscard]] operator const char*() const noexcept { return buf; }

    [[nodiscard]] MirrorState mirrorState() const noexcept { return state_; }

    void applyValue(const char* value, std::size_t length) noexcept {
        if (value == nullptr)
            return;
        const auto copied = std::min(length, static_cast<std::size_t>(MaxL - 1u));
        std::memmove(buf, value, copied);
        buf[copied] = '\0';
        state_ = copied == length ? MirrorState::Confirmed : MirrorState::Invalid;
    }
    void applyResponse(const msg::getString& response) noexcept {
        applyValue(response.chars, response.length);
    }

    [[nodiscard]] detail::AttributeRead readRequest() const noexcept {
        return describeRead(detail::ReadKind::Text);
    }

    StringRO(const StringRO&) = delete;
    StringRO& operator=(const StringRO&) = delete;
    StringRO(StringRO&&) = delete;
    StringRO& operator=(StringRO&&) = delete;

private:
    MirrorState state_ = MirrorState::Unknown;
};

/** Строковый атрибут без зеркала (`MaxL == 0`): только `set` / `append` / `subtract` на шину. */
template<>
class String<0> : public Base {
public:
    static constexpr uint8_t maxl = 0;

    [[nodiscard]] detail::AttributeRead readRequest() const noexcept {
        return describeRead(detail::ReadKind::Text);
    }

    constexpr explicit String(const Component& parent, Id id) noexcept
        : Base(parent, id)
    {}

    void set(const char* text) const noexcept {
        const char* const p = text != nullptr ? text : "";
        pushCmdAssignText(p, cmd::assign::Text::Op::Assign);
    }

    void clear() const noexcept { set(""); }

    void append(const char* suffix) const noexcept {
        if (suffix == nullptr || *suffix == '\0')
            return;
        pushCmdAssignText(suffix, cmd::assign::Text::Op::Append);
    }

    void subtract(uint32_t n) const noexcept {
        if (n == 0u)
            return;
        pushCmdAssignTextSubtract(n);
    }

    void applyResponse(const msg::getString&) const noexcept {}

    String(const String&) = delete;
    String& operator=(const String&) = delete;
    String(String&&) = delete;
    String& operator=(String&&) = delete;
};

} // namespace attr

} // namespace nex
