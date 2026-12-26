#pragma once
#include "fs.hpp"
#include "path.hpp"
namespace io {

enum class BackupPolicy : std::uint8_t { Remove, Keep };
enum class SaveVersion : std::uint8_t { Original, Temporary, Backup };

enum class SavePhase : std::uint8_t { Sync, Close, Rotate, Publish, Cleanup };
struct SaveDetails {
    SavePhase phase{SavePhase::Sync};
    SResult sync{SResult::Ok};
    FResult cleanup{FResult::Ok};
};

class SafeSave : private detail::Fixed {
    IFile &_file;
    Path &_original, &_work;
    IVolume *_volume{};
    BackupPolicy _policy{};
    OpenMode _mode{};
    bool _existing{}, _published{};
    const char *version(SaveVersion v) noexcept {
        (void)makePath(_work, _original.view(), v);
        return _work.c_str();
    }

  public:
    SafeSave(IFile &f, Path &o, Path &w) noexcept : _file(f), _original(o), _work(w) {}
    [[nodiscard]] static FResult makePath(Path &dst, std::string_view s, SaveVersion v) noexcept {
        if (!detail::valid(s) || v > SaveVersion::Backup ||
            (s == "/" && v != SaveVersion::Original))
            return FResult::InvalidPath;
        if (s.size() >= dst.capacity() ||
            dst.capacity() - s.size() < (v == SaveVersion::Original ? 1u : 5u))
            return FResult::NoSpace;
        (void)dst.assign(s);
        if (v != SaveVersion::Original)
            (void)dst.addSuffix(v == SaveVersion::Backup ? ".bak" : ".tmp");
        return FResult::Ok;
    }
    [[nodiscard]] bool isActive() const noexcept { return _volume != nullptr; }
    [[nodiscard]] bool published() const noexcept { return _published; }
    IByteWriter &writer() noexcept { return _file; }
    [[nodiscard]] FResult begin(IVolume &, const char *, OpenMode,
                                BackupPolicy = BackupPolicy::Keep) noexcept;
    [[nodiscard]] FResult commit() noexcept;
    [[nodiscard]] FResult commit(SaveDetails &) noexcept;
    [[nodiscard]] FResult cancel() noexcept;
};
namespace detail {
template <std::size_t N> struct Paths {
    StaticPath<N> original, work;
};
} // namespace detail
template <std::size_t N> class StaticSafeSave final : private detail::Paths<N>, public SafeSave {
  public:
    explicit StaticSafeSave(IFile &f) noexcept : SafeSave(f, this->original, this->work) {}
};
} // namespace io
