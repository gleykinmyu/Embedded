#pragma once
#include <io/stream.hpp>
#include <string_view>
#include <timing/timestamp.hpp>
namespace io::fs {

enum class Status : std::uint8_t {
    Ok,
    EndOfFile,
    EndOfDirectory,
    NotFound,
    AlreadyExists,
    NotMounted,
    NotOpen,
    NotReady,
    InvalidPath,
    InvalidArgument,
    OutOfRange,
    AccessDenied,
    WriteProtected,
    NoSpace,
    Busy,
    IoError,
    Corrupted,
    Unsupported,
    NotEmpty
};
enum class FileAccess : std::uint8_t { Read, Write, ReadWrite };
enum class OpenMode : std::uint8_t { OpenExisting, CreateNew, CreateAlways, OpenAlways };

enum class FileType : std::uint8_t { File, Directory };
enum class FileAttr : std::uint8_t { None = 0, ReadOnly = 1, Hidden = 2, System = 4 };
struct FileInfo {
    StreamOffset size{};
    timing::Timestamp modified{timing::kUnknownTime};
    FileType type{};
    FileAttr attr{};
};
struct DirEntry {
    FileInfo info{};
    std::string_view name{};
};
struct VolumeInfo {
    std::uint64_t capacity{}, free{};
    bool readOnly{};
};
class HostVolume;
class FatVolume;
struct IVolume : private io::detail::Fixed {
    virtual ~IVolume() = default;
    virtual HostVolume *host() noexcept { return nullptr; }
    virtual FatVolume *fat() noexcept { return nullptr; }
    [[nodiscard]] virtual bool isMounted() const noexcept = 0;
    [[nodiscard]] virtual Status mount() noexcept = 0;
    [[nodiscard]] virtual Status unmount() noexcept = 0;
    [[nodiscard]] virtual Status mkdir(const char *) noexcept = 0;
    [[nodiscard]] virtual Status rename(const char *, const char *) noexcept = 0;
    [[nodiscard]] virtual Status remove(const char *) noexcept = 0;
    [[nodiscard]] virtual Status stat(const char *, FileInfo &) noexcept = 0;
    [[nodiscard]] virtual Status info(VolumeInfo &) noexcept = 0;
};
struct IFile : ISeekableStream, private io::detail::Fixed {
    [[nodiscard]] virtual Status open(IVolume &, const char *, FileAccess,
                                       OpenMode = OpenMode::OpenExisting) noexcept = 0;
    [[nodiscard]] virtual Status resize(StreamOffset) noexcept = 0;
    [[nodiscard]] virtual Status close() noexcept = 0;
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;
};
struct IDirectory : private io::detail::Fixed {
    virtual ~IDirectory() = default;
    [[nodiscard]] virtual Status open(IVolume &, const char *) noexcept = 0;
    [[nodiscard]] virtual Status next(DirEntry &) noexcept = 0;
    [[nodiscard]] virtual Status rewind() noexcept = 0;
    [[nodiscard]] virtual Status close() noexcept = 0;
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;
};
namespace detail {
inline io::Status streamError(Status e) noexcept {
    switch (e) {
    case Status::Ok:
        return io::Status::Ok;
    case Status::NotOpen:
        return io::Status::NotOpen;
    case Status::NotReady:
    case Status::NotMounted:
        return io::Status::NotReady;
    case Status::AccessDenied:
    case Status::WriteProtected:
        return io::Status::AccessDenied;
    case Status::OutOfRange:
        return io::Status::OutOfRange;
    case Status::NoSpace:
        return io::Status::NoSpace;
    case Status::Corrupted:
        return io::Status::DataError;
    default:
        return io::Status::IoError;
    }
}
inline bool allowed(FileAccess a, OpenMode m) noexcept {
    return a <= FileAccess::ReadWrite && m <= OpenMode::OpenAlways &&
           (a != FileAccess::Read || m == OpenMode::OpenExisting);
}
} // namespace detail
} // namespace io::fs
