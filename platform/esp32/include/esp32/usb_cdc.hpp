#pragma once
#include <driver/usb_serial_jtag.h>
#include <io/stream.hpp>

namespace esp32 {
// Non-owning, single-consumer adapter. Install the ESP-IDF driver before
// polling and keep it installed for the lifetime of all stream operations.
class UsbCdcStream final : public io::IByteStream {
    static io::Result<std::size_t> result(int n, std::size_t requested) noexcept {
        if (n < 0)
            return {io::Status::IoError, 0};
        auto count = static_cast<std::size_t>(n);
        return {count == requested ? io::Status::Ok : io::Status::WouldBlock, count};
    }

public:
    io::Result<std::size_t> read(io::Bytes bytes) noexcept override {
        if (bytes.empty())
            return {io::Status::Ok, 0};
        return result(usb_serial_jtag_read_bytes(bytes.data(), bytes.size(), 0), bytes.size());
    }
    io::Result<std::size_t> write(io::ConstBytes bytes) noexcept override {
        if (bytes.empty())
            return {io::Status::Ok, 0};
        // Bound each enqueue even when a caller supplies a large span.
        auto chunk = bytes.first(std::min<std::size_t>(bytes.size(), 64));
        return result(usb_serial_jtag_write_bytes(chunk.data(), chunk.size(), 0), bytes.size());
    }
    io::Status sync() noexcept override {
        auto err = usb_serial_jtag_wait_tx_done(0);
        if (err == ESP_ERR_TIMEOUT)
            return io::Status::WouldBlock;
        return err == ESP_OK ? io::Status::Ok : io::Status::IoError;
    }
};
using UsbSerialJtagStream = UsbCdcStream;
} // namespace esp32
