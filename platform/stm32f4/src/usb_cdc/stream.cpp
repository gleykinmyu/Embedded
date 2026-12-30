#include <stm32f4/usb_cdc.hpp>
#include "cdc.h"
namespace stm32f4 {
namespace {
using Result = io::Result<std::size_t>;
using Status = io::Status;

struct Guard {
    uint32_t saved = stm32f4_cdc_lock();
    ~Guard() { stm32f4_cdc_unlock(saved); }
};

static Result transfer(std::size_t count, bool complete) noexcept {
    // Cube can report success even though the LL callback latched a failure.
    switch (stm32f4_cdc_status()) {
    case CDC_ERROR:
        return {Status::IoError, count};
    case CDC_OFFLINE:
        return {Status::NotOpen, count};
    default:
        return {complete ? Status::Ok : Status::WouldBlock, count};
    }
}

}
// Bind only at a poll boundary. A close and reopen during formatting
// must never route the old response into the new session.
bool UsbCdcStream::updateSession() noexcept {
    Guard lock;
    const auto current = stm32f4_cdc_epoch();
    if (session == current)
        return false;
    session = current;
    return true;
}
Result UsbCdcStream::read(io::Bytes bytes) noexcept {
    if (bytes.empty())
        return {Status::Ok, 0};
    Guard lock;
    if (session != stm32f4_cdc_epoch())
        return {Status::NotOpen, 0};
    const auto count = stm32f4_cdc_read(bytes.data(), bytes.size());
    return transfer(count, count != 0);
}
Result UsbCdcStream::write(io::ConstBytes bytes) noexcept {
    if (bytes.empty())
        return {Status::Ok, 0};
    Guard lock;
    if (session != stm32f4_cdc_epoch())
        return {Status::NotOpen, 0};
    const auto count = stm32f4_cdc_write(bytes.data(), bytes.size());
    return transfer(count, count == bytes.size());
}
Status UsbCdcStream::sync() noexcept {
    Guard lock;
    if (stm32f4_cdc_status() == CDC_ERROR)
        return Status::IoError;
    if (session != stm32f4_cdc_epoch())
        return Status::NotOpen;
    return transfer(0, stm32f4_cdc_status() == CDC_READY).status;
}
UsbCdcStream::Readiness UsbCdcStream::readiness() const noexcept {
    Guard lock;
    const auto state = stm32f4_cdc_status();
    if (session != stm32f4_cdc_epoch() || state == CDC_ERROR || state == CDC_OFFLINE)
        return {};
    return {stm32f4_cdc_has_input(), state == CDC_READY};
}
}
