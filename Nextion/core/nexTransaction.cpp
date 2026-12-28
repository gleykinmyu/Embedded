#include "nexTransaction.hpp"

namespace nex {

namespace detail {

namespace {

constexpr std::size_t nextSlotIndex(std::size_t index, std::size_t capacity) noexcept {
    return (index + 1u) % capacity;
}

} // namespace

TransactionQueue::~TransactionQueue() noexcept {
    clear();
}

bool TransactionQueue::isEmpty() const noexcept {
    return count_ == 0u;
}

bool TransactionQueue::isFull() const noexcept {
    return count_ == kCapacity;
}

bool TransactionQueue::push(Transaction tr) noexcept {
    if (isFull()) {
        _status = Status::Full;
        return false;
    }
    if (tr.isEmpty()) {
        _status = Status::EmptyTransaction;
        return false;
    }

    Slot& s = slots_[tail_];
    if (!tr.emplace(s.storage, kMaxObjectSize, kMaxAlign)) {
        _status = Status::EmplaceFailed;
        return false;
    }
    s.data = tr;
    tail_ = nextSlotIndex(tail_, kCapacity);
    ++count_;
    clearError();
    return true;
}

const Transaction* TransactionQueue::peek() const noexcept {
    if (isEmpty())
        return nullptr;
    return &slots_[head_].data;
}

const Transaction* TransactionQueue::at(std::size_t index) const noexcept {
    if (index >= count_)
        return nullptr;
    return &slots_[(head_ + index) % kCapacity].data;
}

void TransactionQueue::pop() noexcept {
    if (isEmpty())
        return;
    Slot& s = slots_[head_];
    s.data.command().destroyIn(s.storage);
    s.data = {};
    head_ = nextSlotIndex(head_, kCapacity);
    --count_;
}

void TransactionQueue::clear() noexcept {
    while (!isEmpty())
        pop();
}

} // namespace detail

Transaction::Transaction(const Command& cmd, WireRoute route, uint8_t tag, Kind kind,
    msg::Status::Mask awaiting_status) noexcept
    : kind(kind)
    , route(route)
    , tag(tag)
    , _command(&cmd)
    , awaiting_status(awaiting_status)
{}

Transaction::Transaction(const Command& cmd, uint8_t page, uint8_t comp, uint8_t tag, Kind kind,
    msg::Status::Mask awaiting_status) noexcept
    : Transaction(cmd, WireRoute{page, comp}, tag, kind, awaiting_status)
{}

bool Transaction::isEmpty() const noexcept {
    return _command == nullptr;
}

const Command& Transaction::command() const noexcept {
    if (_command == nullptr)
        return kEmptyCommand();
    return *_command;
}

bool Transaction::emplace(void* storage, std::size_t maxBytes, std::size_t maxAlign) noexcept {
    if (isEmpty())
        return false;
    if (!_command->emplaceIn(storage, maxBytes, maxAlign))
        return false;
    _command = static_cast<const Command*>(storage);
    return true;
}

msg::Status::Mask Transaction::sessionWaitMask(BkCmd bkcmd) const noexcept {
    // Блокировка очереди: что ждём в pollTimeout после txIdle (не correlate).
    switch (bkcmd) {
    case BkCmd::Off:
    case BkCmd::OnFailure:
        return msg::kAwaitingNone;
    case BkCmd::OnSuccess:
        return awaiting_status & msg::kAwaitingSuccessOnly;
    case BkCmd::Always:
        return awaiting_status;
    }
    return msg::kAwaitingNone;
}

bool Transaction::correlatesWith(const msg::Status& msg, BkCmd bkcmd) const noexcept {
    using Code = msg::Status::Code;
    if (msg.status == Code::AppError
        || msg.status == Code::Unrecognized_Header
        || msg.status == Code::Serial_Overflow)
        return false;

    return msg.codeInMask(awaiting_status & msg::bkcmdAllowedStatus(bkcmd));
}

} // namespace nex
