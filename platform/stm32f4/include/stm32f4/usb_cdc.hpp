#pragma once
#include <io/stream.hpp>
#include <stm32f4/usb_cdc.h>
namespace stm32f4 {
class UsbCdcStream final : public io::IByteStream {
    std::uint32_t session{};

public:
    UsbCdcStream() = default;
    UsbCdcStream(const UsbCdcStream&) = delete;
    UsbCdcStream& operator=(const UsbCdcStream&) = delete;
    // Bind at a protocol boundary. Discard buffered protocol state on change.
    bool updateSession() noexcept;
    io::Result<std::size_t> read(io::Bytes bytes) noexcept override;
    io::Result<std::size_t> write(io::ConstBytes bytes) noexcept override;
    io::Status sync() noexcept override;
    struct Readiness {
        bool readable, writable;
    };
    [[nodiscard]] Readiness readiness() const noexcept;
};
using CdcStream = UsbCdcStream;
}
