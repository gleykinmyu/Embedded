#pragma once
#include <io/fs.hpp>
#include <io/path.hpp>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace io {
class HostVolume : public IVolume {
    friend class HostFile;
    friend class HostDirectory;
    unsigned _handles{};
    bool _mounted{};
    wchar_t _root[MAX_PATH]{};
    FResult resolve(const char *, wchar_t *, bool = false) const noexcept;

  public:
    explicit HostVolume(const wchar_t *root) noexcept;
    HostVolume *host() noexcept override { return this; }
    [[nodiscard]] bool isMounted() const noexcept override { return _mounted; }
    [[nodiscard]] FResult mount() noexcept override;
    [[nodiscard]] FResult unmount() noexcept override;
    [[nodiscard]] FResult mkdir(const char *) noexcept override;
    [[nodiscard]] FResult rename(const char *, const char *) noexcept override;
    [[nodiscard]] FResult remove(const char *) noexcept override;
    [[nodiscard]] FResult stat(const char *, FileInfo &) noexcept override;
    [[nodiscard]] FResult info(VolumeInfo &) noexcept override;
};
class HostFile : public IFile {
    HostVolume *_volume{};
    FileAccess _access{};
    HANDLE _file{};

  public:
    ~HostFile() override { (void)close(); }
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
class HostDirectory : public IDirectory {
    HostVolume *_volume{};
    HANDLE _lock{}, _search{INVALID_HANDLE_VALUE};
    wchar_t _pattern[MAX_PATH]{};
    char _name[4 * MAX_PATH]{};
    bool _end{};

  public:
    ~HostDirectory() override { (void)close(); }
    [[nodiscard]] bool isOpen() const noexcept override { return _volume != nullptr; }
    [[nodiscard]] FResult close() noexcept override;
    [[nodiscard]] FResult open(IVolume &, const char *) noexcept override;
    [[nodiscard]] FResult next(DirEntry &) noexcept override;
    [[nodiscard]] FResult rewind() noexcept override;
};
} // namespace io
