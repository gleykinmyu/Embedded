#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include "../nexConfig.hpp"
#include "nexCommands.hpp"
#include "nexMessages.hpp"
#include "nexStatusMask.hpp"
#include "nexTypes.hpp"

static constexpr std::size_t commandMaximum(std::initializer_list<std::size_t> sizes) {
    std::size_t result = 0;
    for (auto n : sizes) if (n > result) result = n;
    return result;
}

namespace nex {

class TftUpload;

enum class MirrorState : uint8_t { Unknown, Pending, Sent, Confirmed, Invalid };

struct MirrorWrite {
    uint32_t revision = 0;
    MirrorState state = MirrorState::Unknown;
};

struct Transaction {
    /** Вид активной tx: команда, `get` число/строка, transparent (R301). */
    enum class Kind : uint8_t {
        Command,
        GetNumeric,
        GetString,
        TransparentTx,
        RawDataRx,
        TftUpload,
    };

    Kind kind = Kind::Command;
    /** Маршрут для `onStatus` / `onResponse` этой tx. */
    WireRoute route;
    /** Атрибут виджета (`attr::Id`) или `SysVarTag` для зеркал и корреляции `get`. */
    uint8_t tag = 0u;
    uint32_t revision = 0;

private:
    /** До `awaiting_status`: на 32-bit указатель закрывает дыру перед `uint64` Mask (24→16). */
    const Command* _command = nullptr;
    const void* binding_ = nullptr;

public:
    /** Panel status, принимаемые как ответ этой tx; `msg::kAwaitingNone` = NoAwaiting. */
    msg::Status::Mask awaiting_status = msg::kAwaitingAllPanel;

    void bindMirror(const MirrorWrite& mirror) noexcept { binding_ = &mirror; }
    void bindTx(const uint8_t* data) noexcept { binding_ = data; }
    void bindRx(uint8_t* data) noexcept { binding_ = data; }
    [[nodiscard]] MirrorWrite* mirror() const noexcept {
        return const_cast<MirrorWrite*>(static_cast<const MirrorWrite*>(binding_));
    }
    [[nodiscard]] const uint8_t* txBuffer() const noexcept {
        return static_cast<const uint8_t*>(binding_);
    }
    [[nodiscard]] uint8_t* rxBuffer() const noexcept {
        return const_cast<uint8_t*>(txBuffer());
    }

    void bindUpload(TftUpload& upload) noexcept { binding_ = &upload; }
    [[nodiscard]] TftUpload* upload() const noexcept {
        return const_cast<TftUpload*>(static_cast<const TftUpload*>(binding_));
    }

    [[nodiscard]] bool isTransfer() const noexcept {
        return kind == Kind::TransparentTx || kind == Kind::RawDataRx || kind == Kind::TftUpload;
    }

    Transaction() noexcept = default;

    Transaction(const Command& cmd, WireRoute route, uint8_t tag = 0u, Kind kind = Kind::Command,
        msg::Status::Mask awaiting_status = msg::kAwaitingAllPanel) noexcept;

    Transaction(const Command& cmd, uint8_t page, uint8_t comp, uint8_t tag = 0u,
        Kind kind = Kind::Command,
        msg::Status::Mask awaiting_status = msg::kAwaitingAllPanel) noexcept;

    [[nodiscard]] bool isEmpty() const noexcept;
    [[nodiscard]] bool isRead() const noexcept {
        return kind == Kind::GetNumeric || kind == Kind::GetString;
    }

    [[nodiscard]] const Command& command() const noexcept;

    [[nodiscard]] bool emplace(void* storage, std::size_t maxBytes, std::size_t maxAlign) noexcept;

    /** Маска, по которой session ждёт panel-status после TX (NIS §6.13, `pollTimeout`).
     *  Не совпадает с `routeMask`: Off/OnFailure → `msg::kAwaitingNone` (Complete на txIdle). */
    [[nodiscard]] msg::Status::Mask sessionWaitMask(BkCmd bkcmd) const noexcept;

    /** Маска plausibility для route status к активной tx: `awaiting_status` × `msg::bkcmdAllowedStatus`.
     *  Может включать fail-биты при OnFailure, пока session ещё Active (до txIdle). */
    [[nodiscard]] bool correlatesWith(const msg::Status& msg, BkCmd bkcmd) const noexcept;
};


namespace detail {

class TransactionQueue {
public:
    enum class Status : uint8_t {
        OK = 0,
        Full,
        EmptyTransaction,
        EmplaceFailed,
    };

    static const std::size_t kCapacity = static_cast<std::size_t>(NEX_SESSION_QUEUE_CAPACITY);
    // Every built-in command that can be copied into a queue slot.
    // Avoid initializer_list max pulling debug/debug.h from the board include path.
    template<class... Commands>
    struct StorageFor {
        static constexpr std::size_t alignment = commandMaximum({alignof(Commands)...});
        static constexpr std::size_t size = commandMaximum({sizeof(Commands)...});
    };
    using CommandStorage = StorageFor<
        cmd::assign::Text, cmd::assign::TextSubtract, cmd::assign::Numeric,
        cmd::System, cmd::Page, cmd::Cfgpio, cmd::Get,
        cmd::Component, cmd::Move, cmd::WaveForm, cmd::Eeprom, cmd::Play,
        cmd::File, cmd::Directory, cmd::FileStream,
        cmd::gui::ClearScreen, cmd::gui::Picture, cmd::gui::PictureCrop,
        cmd::gui::TextInRegion, cmd::gui::Rect, cmd::gui::Line, cmd::gui::Circle,
        EmptyCommand>;

    static constexpr std::size_t kMaxAlign = CommandStorage::alignment;
    static constexpr std::size_t kMaxObjectSize =
        (CommandStorage::size + kMaxAlign - 1u) / kMaxAlign * kMaxAlign;

    TransactionQueue() noexcept = default;
    ~TransactionQueue() noexcept;

    TransactionQueue(const TransactionQueue&) = delete;
    TransactionQueue& operator=(const TransactionQueue&) = delete;

    [[nodiscard]] Status getStatus() const noexcept { return _status; }
    void clearError() noexcept { _status = Status::OK; }

    [[nodiscard]] bool isEmpty() const noexcept;
    [[nodiscard]] bool isFull() const noexcept;
    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] bool push(Transaction tr) noexcept;
    [[nodiscard]] const Transaction* peek() const noexcept;
    /** `index` от головы (0 = head); `nullptr` если `index >= count()`. */
    [[nodiscard]] const Transaction* at(std::size_t index) const noexcept;
    void pop() noexcept;
    void clear() noexcept;

private:
    static_assert(kCapacity > 0u, "NEX_SESSION_QUEUE_CAPACITY must be > 0");
    struct Slot {
        alignas(kMaxAlign) unsigned char storage[kMaxObjectSize] = {};
        Transaction data = {};
    };

public:
    static constexpr std::size_t kSlotSize = sizeof(Slot);
    static constexpr std::size_t kSlotAlignment = alignof(Slot);

private:
    Slot slots_[kCapacity] = {};
    std::size_t head_ = 0;
    std::size_t tail_ = 0;
    std::size_t count_ = 0;
    Status _status = Status::OK;
};

} // namespace detail

} // namespace nex
