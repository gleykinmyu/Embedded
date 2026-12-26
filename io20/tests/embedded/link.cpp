#include "fat.hpp"
#include <diskio.h>
#include <io/browser.hpp>
#include <io/buffer.hpp>
namespace io::example {
FResult save(IVolume &, IFile &, ConstBytes) noexcept;
}
// Link check only. No physical storage access.
DSTATUS disk_initialize(BYTE) { return STA_NOINIT; }
DSTATUS disk_status(BYTE) { return STA_NOINIT; }
DRESULT disk_read(BYTE, BYTE *, DWORD, UINT) { return RES_NOTRDY; }
DRESULT disk_write(BYTE, const BYTE *, DWORD, UINT) { return RES_NOTRDY; }
DRESULT disk_ioctl(BYTE, BYTE, void *) { return RES_NOTRDY; }
#ifdef IO20_CHECK_ESP32
static int checkIo() {
#else
int main() {
#endif
    using namespace io;
    uint8_t bytes[32]{};
    MemoryStream memory(bytes, 0);
    StaticBufferedWriter<8> out(memory);
    uint8_t sample[]{1, 2, 3};
    if (out.write(sample).count != 3 || out.sync() != SResult::Ok)
        return 1;
    FatVolume volume(0);
    FatDirectory dir;
    FatFile file;
    StaticFileBrowser<3, 96> browser(dir);
    if (volume.mount() != FResult::Ok)
        return 2;
    if (browser.open(volume, "/") != FResult::Ok)
        return 3;
    if (browser.load({0, 3}).result != FResult::Ok)
        return 4;
    return int(example::save(volume, file, sample));
}

#ifdef IO20_CHECK_ESP32
extern "C" void app_main() { (void)checkIo(); }
#endif
