#pragma once
#include "stream.hpp"
#include <string_view>
#include <timing/timestamp.hpp>
namespace io {

enum class FResult : std::uint8_t {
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
struct IVolume : private detail::Fixed {
    virtual ~IVolume() = default;
    virtual HostVolume *host() noexcept { return nullptr; }
    virtual FatVolume *fat() noexcept { return nullptr; }
    [[nodiscard]] virtual bool isMounted() const noexcept = 0;
    [[nodiscard]] virtual FResult mount() noexcept = 0;
    [[nodiscard]] virtual FResult unmount() noexcept = 0;
    [[nodiscard]] virtual FResult mkdir(const char *) noexcept = 0;
    [[nodiscard]] virtual FResult rename(const char *, const char *) noexcept = 0;
    [[nodiscard]] virtual FResult remove(const char *) noexcept = 0;
    [[nodiscard]] virtual FResult stat(const char *, FileInfo &) noexcept = 0;
    [[nodiscard]] virtual FResult info(VolumeInfo &) noexcept = 0;
};
struct IFile : ISeekableStream, private detail::Fixed {
    [[nodiscard]] virtual FResult open(IVolume &, const char *, FileAccess,
                                       OpenMode = OpenMode::OpenExisting) noexcept = 0;
    [[nodiscard]] virtual FResult resize(StreamOffset) noexcept = 0;
    [[nodiscard]] virtual FResult close() noexcept = 0;
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;
};
struct IDirectory : private detail::Fixed {
    virtual ~IDirectory() = default;
    [[nodiscard]] virtual FResult open(IVolume &, const char *) noexcept = 0;
    [[nodiscard]] virtual FResult next(DirEntry &) noexcept = 0;
    [[nodiscard]] virtual FResult rewind() noexcept = 0;
    [[nodiscard]] virtual FResult close() noexcept = 0;
    [[nodiscard]] virtual bool isOpen() const noexcept = 0;
};
namespace detail {
inline SResult streamError(FResult e) noexcept {
    switch (e) {
    case FResult::Ok:
        return SResult::Ok;
    case FResult::NotOpen:
        return SResult::NotOpen;
    case FResult::NotReady:
    case FResult::NotMounted:
        return SResult::NotReady;
    case FResult::AccessDenied:
    case FResult::WriteProtected:
        return SResult::AccessDenied;
    case FResult::OutOfRange:
        return SResult::OutOfRange;
    case FResult::NoSpace:
        return SResult::NoSpace;
    case FResult::Corrupted:
        return SResult::DataError;
    default:
        return SResult::IoError;
    }
}
inline bool allowed(FileAccess a, OpenMode m) noexcept {
    return a <= FileAccess::ReadWrite && m <= OpenMode::OpenAlways &&
           (a != FileAccess::Read || m == OpenMode::OpenExisting);
}
} // namespace detail
} // namespace io
