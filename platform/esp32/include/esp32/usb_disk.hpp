#pragma once
#include <io/block.hpp>
#include <io/stream.hpp>

namespace esp32 {
// Single CDC + read-only MSC device. The disk and strings live until reset.
struct UsbIdentity {
    uint16_t vid,pid;
    const char *manufacturer,*product,*serial;
};
bool startUsbDisk(io::block::IBlockDevice&,UsbIdentity);
class TinyUsbCdcStream final : public io::IByteStream {
public:
    bool terminalReady() const noexcept;
    io::Result<size_t> read(io::Bytes) noexcept override;
    io::Result<size_t> write(io::ConstBytes) noexcept override;
    io::Status sync() noexcept override;
};
}
