#pragma once
#include "cdc.h"
#include <io/stream.hpp>

class CdcStream final : public io::IByteStream {
    using Result = io::Result<std::size_t>;
    using Status = io::Status;

    struct Guard {
        uint32_t saved = usb_lock();
        ~Guard() { usb_unlock(saved); }
    };
    uint32_t session{};
    static Result transfer(std::size_t count, bool complete) noexcept {
        // Cube can report success even though the LL callback latched a failure.
        switch (cdc_status()) {
        case CDC_ERROR:
            return {Status::IoError, count};
        case CDC_OFFLINE:
            return {Status::NotOpen, count};
        default:
            return {complete ? Status::Ok : Status::WouldBlock, count};
        }
    }

public:
    // Bind only at a poll boundary. A close and reopen during formatting
    // must never route the old response into the new session.
    bool updateSession() noexcept {
        Guard lock;
        const auto current = cdc_epoch();
        if (session == current)
            return false;
        session = current;
        return true;
    }
    Result read(io::Bytes bytes) noexcept override {
        if (bytes.empty())
            return {Status::Ok, 0};
        Guard lock;
        if (session != cdc_epoch())
            return {Status::NotOpen, 0};
        const auto count = cdc_read(bytes.data(), bytes.size());
        return transfer(count, count != 0);
    }
    Result write(io::ConstBytes bytes) noexcept override {
        if (bytes.empty())
            return {Status::Ok, 0};
        Guard lock;
        if (session != cdc_epoch())
            return {Status::NotOpen, 0};
        const auto count = cdc_write(bytes.data(), bytes.size());
        return transfer(count, count == bytes.size());
    }
    Status sync() noexcept override {
        Guard lock;
        if (cdc_status() == CDC_ERROR)
            return Status::IoError;
        if (session != cdc_epoch())
            return Status::NotOpen;
        return transfer(0, cdc_status() == CDC_READY).status;
    }
    bool ready(bool outputPending) const noexcept {
        Guard lock;
        return session == cdc_epoch() && cdc_status() == CDC_READY &&
               (cdc_has_input() || outputPending);
    }
};
