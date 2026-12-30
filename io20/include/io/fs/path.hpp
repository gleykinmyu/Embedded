#pragma once
#include <cstring>
#include <io/stream.hpp>
#include <string_view>
namespace io::fs {
namespace detail {
inline bool decode(std::string_view& s, std::uint32_t& c) noexcept {
    if (s.empty())
        return false;
    c = (unsigned char)s.front();
    s.remove_prefix(1);
    if (c < 128)
        return c != 0;
    if (c < 194 || c > 244)
        return false;
    int n = c < 224 ? 1 : c < 240 ? 2 : 3;
    unsigned min = n == 1 ? 128 : n == 2 ? 2048 : 65536;
    c &= 63 >> n;
    while (n--) {
        if (s.empty())
            return false;
        unsigned b = (unsigned char)s.front();
        s.remove_prefix(1);
        if ((b & 192) != 128)
            return false;
        c = c * 64 + (b & 63);
    }
    return c >= min && c <= 0x10ffff && (c < 0xd800 || c > 0xdfff);
}
inline bool component(std::string_view s) noexcept {
    if (s.empty() || s == "." || s == ".." || s.find_first_of("/\\:") != s.npos)
        return false;
    std::uint32_t c;
    while (!s.empty())
        if (!decode(s, c))
            return false;
    return true;
}
inline bool valid(std::string_view s) noexcept {
    if (s == "/")
        return true;
    if (!s.starts_with('/'))
        return false;
    do {
        s.remove_prefix(1);
        auto n = s.find('/');
        if (!component(s.substr(0, n)))
            return false;
        if (n == s.npos)
            return true;
        s.remove_prefix(n);
    } while (true);
}
inline constexpr bool equalAsciiIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size())
        return false;
    constexpr auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; };
    for (std::size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return true;
}
inline std::string_view ext(std::string_view s) noexcept {
    auto i = s.rfind('.');
    return i && i != s.npos ? s.substr(i) : std::string_view{};
}
} // namespace detail
class Path : private io::detail::Fixed {
    std::span<char> _buf;
    std::size_t _len{};
    bool put(std::size_t i, std::string_view s, bool slash = false) noexcept {
        if (i + slash >= capacity() || s.size() >= capacity() - i - slash)
            return false;
        if (s.size())
            std::memmove(_buf.data() + i + slash, s.data(), s.size());
        if (slash)
            _buf[i] = '/';
        _len = i + slash + s.size();
        _buf[_len] = 0;
        return true;
    }

public:
    explicit Path(std::span<char> b) noexcept : _buf(b) { clear(); }
    void clear() noexcept { put(0, "/"); }
    [[nodiscard]] const char* c_str() const noexcept { return _len ? _buf.data() : "/"; }
    [[nodiscard]] std::string_view view() const noexcept { return {c_str(), size()}; }
    [[nodiscard]] std::size_t capacity() const noexcept { return _buf.size(); }
    [[nodiscard]] std::size_t size() const noexcept { return _len ? _len : 1; }
    [[nodiscard]] bool isRoot() const noexcept { return size() == 1; }
    [[nodiscard]] std::string_view filename() const noexcept {
        return view().substr(view().rfind('/') + 1);
    }
    [[nodiscard]] std::string_view extension() const noexcept { return detail::ext(filename()); }
    [[nodiscard]] std::string_view stem() const noexcept {
        return filename().substr(0, filename().size() - extension().size());
    }
    [[nodiscard]] bool assign(std::string_view s) noexcept { return detail::valid(s) && put(0, s); }
    [[nodiscard]] bool append(std::string_view s) noexcept {
        return detail::component(s) && put(size(), s, !isRoot());
    }
    [[nodiscard]] bool replaceFilename(std::string_view s) noexcept {
        return detail::component(s) && put(size() - filename().size(), s);
    }
    [[nodiscard]] bool replaceExtension(std::string_view s) noexcept {
        if (isRoot() || (!s.empty() && (!s.starts_with('.') || !detail::component(s))))
            return false;
        auto base = stem();
        if ((s.empty() && (base == "." || base == "..")))
            return false;
        return put(size() - extension().size(), s);
    }
    [[nodiscard]] bool parent() noexcept {
        return !isRoot() && put(std::max<std::size_t>(1, view().rfind('/')), {});
    }
    [[nodiscard]] bool addSuffix(std::string_view s) noexcept {
        return !isRoot() && detail::component(s) && put(size(), s);
    }
};
template<std::size_t N>
class StaticPath final : private io::detail::Storage<char, N>, public Path {
    static_assert(N >= 2);

public:
    StaticPath() noexcept : Path(this->data) {}
    StaticPath(const StaticPath& o) noexcept : StaticPath() { (void)assign(o.view()); }
    StaticPath& operator=(const StaticPath& o) noexcept {
        (void)assign(o.view());
        return *this;
    }
};
} // namespace io::fs
