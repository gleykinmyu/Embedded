#include "host.hpp"
#include "ticks.hpp"
#include "../resize.hpp"
#include <cwchar>
namespace io::fs {
using F = Status;
using S = io::Status;
namespace {
F error(DWORD e = GetLastError()) noexcept {
    switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return F::NotFound;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
        return F::AlreadyExists;
    case ERROR_DIR_NOT_EMPTY:
        return F::NotEmpty;
    case ERROR_ACCESS_DENIED:
        return F::AccessDenied;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return F::Busy;
    case ERROR_DISK_FULL:
        return F::NoSpace;
    case ERROR_WRITE_PROTECT:
        return F::WriteProtected;
    case ERROR_INVALID_NAME:
        return F::InvalidPath;
    case ERROR_NOT_READY:
        return F::NotReady;
    default:
        return F::IoError;
    }
}
template <class T> F metadata(const T &d, FileInfo &out) noexcept {
    auto attr = d.dwFileAttributes;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT)
        return F::InvalidPath;
    auto n = (std::uint64_t(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    if (attr & FILE_ATTRIBUTE_DIRECTORY)
        n = 0;
    if (n > kMaxOffset)
        return F::OutOfRange;
    auto ticks = (std::uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32) |
                 d.ftLastWriteTime.dwLowDateTime;
    out = {StreamOffset(n), detail::fromTicks(ticks),
           attr & FILE_ATTRIBUTE_DIRECTORY ? FileType::Directory : FileType::File,
           FileAttr(attr & 7)};
    return F::Ok;
}
} // namespace
HostVolume::HostVolume(const wchar_t *r) noexcept {
    if (!r || !*r)
        return;
    auto n = GetFullPathNameW(r, MAX_PATH, _root, nullptr);
    if (!n || n >= MAX_PATH || _root[1] != L':')
        _root[0] = 0;
    else if (n > 3 && _root[n - 1] == L'\\')
        _root[n - 1] = 0;
}
F HostVolume::mount() noexcept {
    if (_mounted)
        return F::Ok;
    auto a = GetFileAttributesW(_root);
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY))
        return F::NotReady;
    if (a & FILE_ATTRIBUTE_REPARSE_POINT)
        return F::InvalidPath;
    _mounted = true;
    return F::Ok;
}
F HostVolume::unmount() noexcept {
    if (_handles)
        return F::Busy;
    _mounted = false;
    return F::Ok;
}
F HostVolume::resolve(const char *p, wchar_t *out, bool root) const noexcept {
    if (!_mounted)
        return F::NotMounted;
    if (!p || !detail::valid(p) || (!root && !p[1]))
        return F::InvalidPath;
    std::wcscpy(out, _root);
    std::string_view s(p + 1);
    while (!s.empty()) {
        auto pos = s.find('/');
        auto name = s.substr(0, pos);
        if (name.back() == '.' || name.back() == ' ' || name.find_first_of("<>\"|?*") != s.npos ||
            name.size() > MAX_PATH * 4)
            return F::InvalidPath;
        auto n = std::wcslen(out);
        if (out[n - 1] != L'\\')
            out[n++] = L'\\';
        if (n >= MAX_PATH - 3)
            return F::InvalidPath;
        auto m = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), int(name.size()),
                                     out + n, int(MAX_PATH - n - 3));
        if (!m)
            return F::InvalidPath;
        out[n + m] = 0;
        auto len = std::wcscspn(out + n, L".");
        while (len && out[n + len - 1] == ' ')
            --len;
        for (auto reserved : {L"CON", L"AUX", L"NUL", L"PRN", L"CONIN$", L"CONOUT$"})
            if (len == std::wcslen(reserved) && !_wcsnicmp(out + n, reserved, len))
                return F::InvalidPath;
        if (len == 4 && std::wcschr(L"0123456789¹²³", out[n + 3]) &&
            (!_wcsnicmp(out + n, L"COM", 3) || !_wcsnicmp(out + n, L"LPT", 3)))
            return F::InvalidPath;
        auto a = GetFileAttributesW(out);
        if (a == INVALID_FILE_ATTRIBUTES) {
            auto e = error();
            return pos == s.npos && e == F::NotFound ? F::Ok : e;
        }
        if (a & FILE_ATTRIBUTE_REPARSE_POINT)
            return F::InvalidPath;
        if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
            HANDLE h = CreateFileW(out, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return error();
            BY_HANDLE_FILE_INFORMATION info{};
            bool ok = GetFileInformationByHandle(h, &info);
            CloseHandle(h);
            if (!ok)
                return F::IoError;
            if (info.nNumberOfLinks != 1)
                return F::InvalidPath;
        }
        if (pos == s.npos)
            break;
        s.remove_prefix(pos + 1);
    }
    return F::Ok;
}
F HostVolume::mkdir(const char *p) noexcept {
    wchar_t b[MAX_PATH];
    auto e = resolve(p, b);
    if (e != F::Ok)
        return e;
    return CreateDirectoryW(b, nullptr) ? F::Ok : error();
}
F HostVolume::stat(const char *p, FileInfo &i) noexcept {
    wchar_t b[MAX_PATH];
    auto e = resolve(p, b, true);
    if (e != F::Ok)
        return e;
    WIN32_FILE_ATTRIBUTE_DATA d;
    return GetFileAttributesExW(b, GetFileExInfoStandard, &d) ? metadata(d, i) : error();
}
F HostVolume::rename(const char *p, const char *q) noexcept {
    wchar_t b[MAX_PATH], c[MAX_PATH];
    auto e = resolve(p, b);
    if (e != F::Ok)
        return e;
    e = resolve(q, c);
    if (e != F::Ok)
        return e;
    if (GetFileAttributesW(c) != INVALID_FILE_ATTRIBUTES)
        return F::AlreadyExists;
    return MoveFileExW(b, c, 0) ? F::Ok : error();
}
F HostVolume::remove(const char *p) noexcept {
    wchar_t b[MAX_PATH];
    auto e = resolve(p, b);
    if (e != F::Ok)
        return e;
    auto a = GetFileAttributesW(b);
    if (a == INVALID_FILE_ATTRIBUTES)
        return error();
    return (a & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(b) : DeleteFileW(b)) ? F::Ok : error();
}
F HostVolume::info(VolumeInfo &i) noexcept {
    if (!_mounted)
        return F::NotMounted;
    ULARGE_INTEGER total, avail;
    DWORD flags;
    if (!GetDiskFreeSpaceExW(_root, &avail, &total, nullptr))
        return error();
    wchar_t drive[] = {_root[0], L':', L'\\', 0};
    if (!GetVolumeInformationW(drive, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0))
        return error();
    i = {total.QuadPart, avail.QuadPart, bool(flags & FILE_READ_ONLY_VOLUME)};
    return F::Ok;
}
F HostFile::open(IVolume &v, const char *p, FileAccess a, OpenMode m) noexcept {
    if (isOpen())
        return F::Busy;
    auto h = v.host();
    if (!h || !detail::allowed(a, m))
        return F::InvalidArgument;
    wchar_t b[MAX_PATH];
    auto e = h->resolve(p, b);
    if (e != F::Ok)
        return e;
    FileInfo i;
    e = h->stat(p, i);
    if (e != F::Ok && e != F::NotFound)
        return e;
    constexpr DWORD modes[] = {OPEN_EXISTING, CREATE_NEW, CREATE_ALWAYS, OPEN_ALWAYS};
    _file =
        CreateFileW(b,
                    a == FileAccess::Read    ? GENERIC_READ
                    : a == FileAccess::Write ? GENERIC_WRITE
                                             : GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ, nullptr, modes[int(m)], FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (_file == INVALID_HANDLE_VALUE)
        return error();
    _volume = h;
    ++h->_handles;
    _access = a;
    return F::Ok;
}
F HostFile::close() noexcept {
    if (!isOpen())
        return F::Ok;
    --_volume->_handles;
    _volume = nullptr;
    return CloseHandle(_file) ? F::Ok : error();
}
S HostFile::sync() noexcept {
    if (!isOpen())
        return S::NotOpen;
    return _access == FileAccess::Read || FlushFileBuffers(_file) ? S::Ok
                                                                  : detail::streamError(error());
}
Result<StreamOffset> HostFile::size() const noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    LARGE_INTEGER n;
    if (!GetFileSizeEx(_file, &n))
        return {S::IoError, 0};
    if (std::uint64_t(n.QuadPart) > kMaxOffset)
        return {S::Overflow, 0};
    return {S::Ok, StreamOffset(n.QuadPart)};
}
Result<StreamOffset> HostFile::tell() const noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    LARGE_INTEGER n;
    if (!SetFilePointerEx(_file, {}, &n, FILE_CURRENT))
        return {S::IoError, 0};
    if (std::uint64_t(n.QuadPart) > kMaxOffset)
        return {S::Overflow, 0};
    return {S::Ok, StreamOffset(n.QuadPart)};
}
S HostFile::seek(StreamOffset n) noexcept {
    auto l = size();
    if (l.status != S::Ok)
        return l.status;
    if (n > l.value)
        return S::OutOfRange;
    LARGE_INTEGER off, pos;
    off.QuadPart = n;
    return SetFilePointerEx(_file, off, &pos, FILE_BEGIN) && pos.QuadPart == off.QuadPart
               ? S::Ok
               : S::IoError;
}
F HostFile::resize(StreamOffset n) noexcept {
    if (std::uint64_t(n) > INT64_MAX)
        return F::OutOfRange;
    return detail::resizeFile(*this, _access, n,
                              [this] { return SetEndOfFile(_file) ? F::Ok : error(); });
}
Result<std::size_t> HostFile::read(Bytes b) noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    if (_access == FileAccess::Write)
        return {S::AccessDenied, 0};
    std::size_t n = 0;
    while (n < b.size()) {
        DWORD done = 0;
        if (!ReadFile(_file, b.data() + n, DWORD(std::min<std::size_t>(MAXDWORD, b.size() - n)),
                      &done, nullptr))
            return {detail::streamError(error()), n + done};
        if (!done)
            return {S::EndOfStream, n};
        n += done;
    }
    return {S::Ok, n};
}
Result<std::size_t> HostFile::write(ConstBytes b) noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    if (_access == FileAccess::Read)
        return {S::AccessDenied, 0};
    auto pos = tell();
    if (pos.status != S::Ok)
        return {pos.status, 0};
    if (b.size() > std::min<std::uint64_t>(INT64_MAX, kMaxOffset) - pos.value)
        return {S::Overflow, 0};
    std::size_t n = 0;
    while (n < b.size()) {
        DWORD done = 0;
        if (!WriteFile(_file, b.data() + n, DWORD(std::min<std::size_t>(MAXDWORD, b.size() - n)),
                       &done, nullptr))
            return {detail::streamError(error()), n + done};
        if (!done)
            return {S::NoSpace, n};
        n += done;
    }
    return {S::Ok, n};
}
F HostDirectory::open(IVolume &v, const char *p) noexcept {
    if (isOpen())
        return F::Busy;
    auto h = v.host();
    if (!h)
        return F::InvalidArgument;
    auto e = h->resolve(p, _pattern, true);
    if (e != F::Ok)
        return e;
    FileInfo i;
    e = h->stat(p, i);
    if (e != F::Ok)
        return e;
    if (i.type != FileType::Directory)
        return F::InvalidPath;
    _lock = CreateFileW(_pattern, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (_lock == INVALID_HANDLE_VALUE)
        return error();
    std::wcscat(_pattern, L"\\*");
    _volume = h;
    ++h->_handles;
    _end = false;
    return F::Ok;
}
F HostDirectory::rewind() noexcept {
    if (!isOpen())
        return F::NotOpen;
    _end = false;
    auto h = _search;
    _search = INVALID_HANDLE_VALUE;
    return h == INVALID_HANDLE_VALUE || FindClose(h) ? F::Ok : error();
}
F HostDirectory::close() noexcept {
    if (!isOpen())
        return F::Ok;
    auto e = rewind();
    --_volume->_handles;
    _volume = nullptr;
    return CloseHandle(_lock) ? e : error();
}
F HostDirectory::next(DirEntry &o) noexcept {
    o = {};
    if (!isOpen())
        return F::NotOpen;
    if (_end)
        return F::EndOfDirectory;
    WIN32_FIND_DATAW d;
    for (;;) {
        bool first = _search == INVALID_HANDLE_VALUE;
        if (first)
            _search = FindFirstFileW(_pattern, &d);
        if (first ? _search == INVALID_HANDLE_VALUE : !FindNextFileW(_search, &d)) {
            auto code = GetLastError();
            if (code != ERROR_NO_MORE_FILES && code != ERROR_FILE_NOT_FOUND)
                return error(code);
            _end = true;
            return F::EndOfDirectory;
        }
        if (!std::wcscmp(d.cFileName, L".") || !std::wcscmp(d.cFileName, L".."))
            continue;
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, d.cFileName, -1, _name,
                                 sizeof _name, nullptr, nullptr))
            return F::InvalidPath;
        auto e = metadata(d, o.info);
        if (e == F::Ok)
            o.name = _name;
        return e;
    }
}
} // namespace io::fs
