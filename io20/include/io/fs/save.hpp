#pragma once
#include "fs.hpp"
#include "path.hpp"
namespace io::fs {

enum class BackupPolicy : std::uint8_t { Remove, Keep };
enum class SaveVersion : std::uint8_t { Original, Temporary, Backup };

namespace detail {
inline constexpr std::string_view tempSuffix = ".tmp";
inline constexpr std::string_view backupSuffix = ".bak";
inline constexpr auto maxSuffixSize = tempSuffix.size() > backupSuffix.size() ? tempSuffix.size()
                                                                              : backupSuffix.size();

inline constexpr bool reservedSuffix(std::string_view name) noexcept {
    const auto endsWith = [name](std::string_view suffix) {
        return name.size() >= suffix.size() &&
               equalAsciiIgnoreCase(name.substr(name.size() - suffix.size()), suffix);
    };
    return endsWith(tempSuffix) || endsWith(backupSuffix);
}
} // namespace detail

enum class SavePhase : std::uint8_t { Sync, Close, Rotate, Publish, Cleanup };
struct SaveDetails {
    SavePhase phase{SavePhase::Sync};
    io::Status sync{io::Status::Ok};
    Status cleanup{Status::Ok};
};

class SafeSave : private io::detail::Fixed {
    IFile& _file;
    Path &_original, &_work;
    IVolume* _volume{};
    BackupPolicy _policy{};
    OpenMode _mode{};
    bool _existing{}, _published{};
    const char* version(SaveVersion v) noexcept {
        (void)makePath(_work, _original.view(), v);
        return _work.c_str();
    }

public:
    SafeSave(IFile& f, Path& o, Path& w) noexcept : _file(f), _original(o), _work(w) {}
    [[nodiscard]] static Status makePath(Path& dst, std::string_view s, SaveVersion v) noexcept {
        if (!detail::valid(s) || v > SaveVersion::Backup ||
            (s == "/" && v != SaveVersion::Original))
            return Status::InvalidPath;
        std::string_view suffix;
        if (v == SaveVersion::Backup)
            suffix = detail::backupSuffix;
        else if (v == SaveVersion::Temporary)
            suffix = detail::tempSuffix;
        if (s.size() >= dst.capacity() || dst.capacity() - s.size() <= suffix.size())
            return Status::NoSpace;
        (void)dst.assign(s);
        if (!suffix.empty())
            (void)dst.addSuffix(suffix);
        return Status::Ok;
    }
    [[nodiscard]] bool isActive() const noexcept { return _volume != nullptr; }
    [[nodiscard]] bool published() const noexcept { return _published; }
    IByteWriter& writer() noexcept { return _file; }
    [[nodiscard]] Status begin(IVolume&, const char*, OpenMode,
                               BackupPolicy = BackupPolicy::Keep) noexcept;
    [[nodiscard]] Status commit() noexcept;
    [[nodiscard]] Status commit(SaveDetails&) noexcept;
    [[nodiscard]] Status cancel() noexcept;
};
namespace detail {
template<std::size_t N>
struct Paths {
    StaticPath<N> original, work;
};
} // namespace detail
template<std::size_t N>
class StaticSafeSave final : private detail::Paths<N>, public SafeSave {
public:
    explicit StaticSafeSave(IFile& f) noexcept : SafeSave(f, this->original, this->work) {}
};
} // namespace io::fs
