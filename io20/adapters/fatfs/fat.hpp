#pragma once
#include <ff.h>
#include <io/fs/fs.hpp>
#include <io/fs/path.hpp>
static_assert(_FS_LOCK > 0 && _USE_LFN && _LFN_UNICODE && _MIN_SS == _MAX_SS && sizeof(TCHAR) == 2);
namespace io::fs {
class FatVolume : public IVolume {
    friend class FatFile;
    friend class FatDirectory;
    unsigned _handles{};
    bool _mounted{};
    FATFS _fs{};
    TCHAR _drive[4]{};
    using Native = TCHAR[512];
    Status path(const char *, Native &, bool = false) const noexcept;

  public:
    explicit FatVolume(unsigned d) noexcept {
        _drive[0] = d < _VOLUMES && d < 10 ? TCHAR('0' + d) : 0;
        _drive[1] = ':';
        _drive[2] = '/';
    }
    ~FatVolume() override { (void)unmount(); }
    FatVolume *fat() noexcept override { return this; }
    [[nodiscard]] bool isMounted() const noexcept override { return _mounted; }
    [[nodiscard]] Status mount() noexcept override;
    [[nodiscard]] Status unmount() noexcept override;
    [[nodiscard]] Status mkdir(const char *) noexcept override;
    [[nodiscard]] Status rename(const char *, const char *) noexcept override;
    [[nodiscard]] Status remove(const char *) noexcept override;
    [[nodiscard]] Status stat(const char *, FileInfo &) noexcept override;
    [[nodiscard]] Status info(VolumeInfo &) noexcept override;
};
class FatFile : public IFile {
    FatVolume *_volume{};
    FileAccess _access{};
    FIL _file{};

  public:
    ~FatFile() override { (void)close(); }
    [[nodiscard]] bool isOpen() const noexcept override { return _volume != nullptr; }
    [[nodiscard]] Status close() noexcept override;
    [[nodiscard]] Status open(IVolume &, const char *, FileAccess,
                               OpenMode = OpenMode::OpenExisting) noexcept override;
    [[nodiscard]] Status resize(StreamOffset) noexcept override;
    Result<std::size_t> read(Bytes) noexcept override;
    Result<std::size_t> write(ConstBytes) noexcept override;
    [[nodiscard]] io::Status seek(StreamOffset) noexcept override;
    [[nodiscard]] io::Status sync() noexcept override;
    Result<StreamOffset> size() const noexcept override;
    Result<StreamOffset> tell() const noexcept override;
};
class FatDirectory : public IDirectory {
    FatVolume *_volume{};
    DIR _dir{};
    char _name[3 * _MAX_LFN + 1]{};

  public:
    ~FatDirectory() override { (void)close(); }
    [[nodiscard]] bool isOpen() const noexcept override { return _volume != nullptr; }
    [[nodiscard]] Status close() noexcept override;
    [[nodiscard]] Status open(IVolume &, const char *) noexcept override;
    [[nodiscard]] Status next(DirEntry &) noexcept override;
    [[nodiscard]] Status rewind() noexcept override;
};
} // namespace io::fs
