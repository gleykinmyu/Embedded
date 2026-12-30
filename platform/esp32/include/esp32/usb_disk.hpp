#pragma once
#include <io/block.hpp>
#include <io/stream.hpp>

namespace esp32 {
// CDC + read-only MSC with optional writable second LUN. The disk and strings live until reset.
struct UsbIdentity {
    uint16_t vid,pid;
    const char *manufacturer,*product,*serial;
};
bool startUsbDisk(io::block::IBlockDevice&,UsbIdentity,io::block::IBlockDevice* exchange=nullptr,
                  void (*discardInterrupted)()=nullptr);
// Only the consumer may access LUN 1 while it is frozen after SCSI eject.
bool exchangeEjected();
void remountExchange();
// Schedule a snapshot update in the USB task. The callback must not block.
// LUN 0 briefly reports no medium before the change notification. Reopen files
// after remount. CDC and the exchange volume remain available.
void refreshExport(void (*publish)());
class TinyUsbCdcStream final : public io::IByteStream {
public:
    bool terminalReady() const noexcept;
    io::Result<size_t> read(io::Bytes) noexcept override;
    io::Result<size_t> write(io::ConstBytes) noexcept override;
    io::Status sync() noexcept override;
};
}
