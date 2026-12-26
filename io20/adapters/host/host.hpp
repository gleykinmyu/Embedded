#pragma once
#include <io/fs/fs.hpp>
#include <io/fs/path.hpp>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace io::fs {
class HostVolume : public IVolume {
    friend class HostFile;
    friend class HostDirectory;
    unsigned _handles{};
    bool _mounted{};
    wchar_t _root[MAX_PATH]{};
    Status resolve(const char *, wchar_t *, bool = false) const noexcept;

  public:
    explicit HostVolume(const wchar_t *root) noexcept;
    HostVolume *host() noexcept override { return this; }
    [[nodiscard]] bool isMounted() const noexcept override { return _mounted; }
    [[nodiscard]] Status mount() noexcept override;
    [[nodiscard]] Status unmount() noexcept override;
    [[nodiscard]] Status mkdir(const char *) noexcept override;
    [[nodiscard]] Status rename(const char *, const char *) noexcept override;
    [[nodiscard]] Status remove(const char *) noexcept override;
    [[nodiscard]] Status stat(const char *, FileInfo &) noexcept override;
    [[nodiscard]] Status info(VolumeInfo &) noexcept override;
};
class HostFile : public IFile {
    HostVolume *_volume{};
    FileAccess _access{};
    HANDLE _file{};

  public:
    ~HostFile() override { (void)close(); }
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
class HostDirectory : public IDirectory {
    HostVolume *_volume{};
    HANDLE _lock{}, _search{INVALID_HANDLE_VALUE};
    wchar_t _pattern[MAX_PATH]{};
    char _name[4 * MAX_PATH]{};
    bool _end{};

  public:
    ~HostDirectory() override { (void)close(); }
    [[nodiscard]] bool isOpen() const noexcept override { return _volume != nullptr; }
    [[nodiscard]] Status close() noexcept override;
    [[nodiscard]] Status open(IVolume &, const char *) noexcept override;
    [[nodiscard]] Status next(DirEntry &) noexcept override;
    [[nodiscard]] Status rewind() noexcept override;
};
} // namespace io::fs
