#pragma once
#include <ff.h>
#include <io/fs.hpp>
#include <io/path.hpp>
static_assert(_FS_LOCK > 0 && _USE_LFN && _LFN_UNICODE && _MIN_SS == _MAX_SS && sizeof(TCHAR) == 2);
namespace io {
class FatVolume : public IVolume {
    friend class FatFile;
    friend class FatDirectory;
    unsigned _handles{};
    bool _mounted{};
    FATFS _fs{};
    TCHAR _drive[4]{};
    FResult path(const char *, TCHAR *, bool = false) const noexcept;

  public:
    explicit FatVolume(unsigned d) noexcept {
        _drive[0] = d < _VOLUMES && d < 10 ? TCHAR('0' + d) : 0;
        _drive[1] = ':';
        _drive[2] = '/';
    }
    ~FatVolume() override { (void)unmount(); }
    FatVolume *fat() noexcept override { return this; }
    [[nodiscard]] bool isMounted() const noexcept override { return _mounted; }
    [[nodiscard]] FResult mount() noexcept override;
    [[nodiscard]] FResult unmount() noexcept override;
    [[nodiscard]] FResult mkdir(const char *) noexcept override;
    [[nodiscard]] FResult rename(const char *, const char *) noexcept override;
    [[nodiscard]] FResult remove(const char *) noexcept override;
    [[nodiscard]] FResult stat(const char *, FileInfo &) noexcept override;
    [[nodiscard]] FResult info(VolumeInfo &) noexcept override;
};
class FatFile : public IFile {
    FatVolume *_volume{};
    FileAccess _access{};
    FIL _file{};

  public:
    ~FatFile() override { (void)close(); }
    [[nodiscard]] bool isOpen() const noexcept override { return _volume != nullptr; }
    [[nodiscard]] FResult close() noexcept override;
    [[nodiscard]] FResult open(IVolume &, const char *, FileAccess,
                               OpenMode = OpenMode::OpenExisting) noexcept override;
    [[nodiscard]] FResult resize(StreamOffset) noexcept override;
    Result<std::size_t> read(Bytes) noexcept override;
    Result<std::size_t> write(ConstBytes) noexcept override;
    [[nodiscard]] Status seek(StreamOffset) noexcept override;
    [[nodiscard]] Status sync() noexcept override;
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
    [[nodiscard]] FResult close() noexcept override;
    [[nodiscard]] FResult open(IVolume &, const char *) noexcept override;
    [[nodiscard]] FResult next(DirEntry &) noexcept override;
    [[nodiscard]] FResult rewind() noexcept override;
};
} // namespace io
