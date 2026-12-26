#pragma once
#include "fs.hpp"
#include "path.hpp"
#include <mem/range.hpp>
namespace io::fs {
using Range = mem::Range<std::size_t>;
struct BrowserEntry {
    FileInfo info;
    Range name;
};
struct [[nodiscard]] ScanResult {
    Status result;
    std::size_t count;
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return result == Status::Ok; }
};
struct [[nodiscard]] LoadResult {
    Status result;
    Range range;
    bool hasMore;
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return result == Status::Ok; }
};
struct IFileFilter {
    virtual ~IFileFilter() = default;
    [[nodiscard]] virtual bool accept(const DirEntry &) const noexcept = 0;
};
class ExtensionFilter final : public IFileFilter {
    std::string_view _ext;
    static char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

  public:
    explicit ExtensionFilter(std::string_view e) noexcept : _ext(e) {}
    [[nodiscard]] bool accept(const DirEntry &e) const noexcept override {
        if (e.info.type == FileType::Directory)
            return true;
        auto s = detail::ext(e.name);
        if (s.size() != _ext.size())
            return false;
        for (std::size_t i = 0; i < s.size(); i++)
            if (lower(s[i]) != lower(_ext[i]))
                return false;
        return true;
    }
};
class FileBrowser : private io::detail::Fixed {
    IDirectory &_dir;
    std::span<BrowserEntry> _entries;
    std::span<char> _names;
    const IFileFilter *_filter{};
    Range _cache{}, _last{};
    bool _more{}, _valid{}, _positioned{}, _held{};
    std::size_t _index{};
    DirEntry _next{};
    void reset() noexcept {
        _cache = _last = {};
        _valid = _positioned = _held = false;
    }
    Status peek() noexcept;
    Status position(std::size_t) noexcept;
    LoadResult fill(Range) noexcept;

  public:
    FileBrowser(IDirectory &d, std::span<BrowserEntry> e, std::span<char> n) noexcept
        : _dir(d), _entries(e), _names(n) {}
    [[nodiscard]] Status open(IVolume &v, const char *p) noexcept {
        if (isOpen())
            return Status::Busy;
        reset();
        auto e = _dir.open(v, p);
        _index = 0;
        _positioned = e == Status::Ok;
        return e;
    }
    [[nodiscard]] bool isOpen() const noexcept { return _dir.isOpen(); }
    [[nodiscard]] Status close() noexcept {
        reset();
        return _dir.close();
    }
    void setFilter(const IFileFilter *f) noexcept {
        _filter = f;
        reset();
    }
    [[nodiscard]] Range cached() const noexcept { return _cache; }
    [[nodiscard]] DirEntry entry(std::size_t i) const noexcept {
        if (i < _cache.first || i >= _cache.end())
            return {};
        auto &e = _entries[i - _cache.first];
        return {e.info, {_names.data() + e.name.first, e.name.count}};
    }
    ScanResult scan() noexcept;
    LoadResult load(Range) noexcept;
    LoadResult refresh() noexcept {
        _positioned = _valid = false;
        return load(_last);
    }
};
namespace detail {
template <std::size_t N, std::size_t M> struct Cache {
    std::array<BrowserEntry, N> entries;
    std::array<char, M> names;
};
} // namespace detail
template <std::size_t N, std::size_t M>
class StaticFileBrowser final : private detail::Cache<N, M>, public FileBrowser {
  public:
    explicit StaticFileBrowser(IDirectory &d) noexcept
        : FileBrowser(d, this->entries, this->names) {}
};
} // namespace io::fs
