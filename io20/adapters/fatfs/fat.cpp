#include <algorithm>
#include <climits>
#include "fat.hpp"
#include "../resize.hpp"
#include <diskio.h>
#include <iterator>
namespace io::fs {
using F = Status;
using S = io::Status;
namespace {
bool mounted[_VOLUMES]{};
F result(FRESULT r) noexcept {
    switch (r) {
    case FR_OK:
        return F::Ok;
    case FR_NO_FILE:
    case FR_NO_PATH:
        return F::NotFound;
    case FR_INVALID_NAME:
    case FR_INVALID_DRIVE:
        return F::InvalidPath;
    case FR_LOCKED:
    case FR_TOO_MANY_OPEN_FILES:
    case FR_TIMEOUT:
        return F::Busy;
    case FR_NOT_READY:
        return F::NotReady;
    case FR_NO_FILESYSTEM:
    case FR_INT_ERR:
        return F::Corrupted;
    case FR_WRITE_PROTECTED:
        return F::WriteProtected;
    case FR_DENIED:
        return F::AccessDenied;
    case FR_EXIST:
        return F::AlreadyExists;
    case FR_INVALID_PARAMETER:
        return F::InvalidArgument;
    case FR_NOT_ENABLED:
        return F::NotMounted;
    default:
        return F::IoError;
    }
}
F metadata(const FILINFO& d, FileInfo& i) noexcept {
    if (std::uint64_t(d.fsize) > kMaxOffset)
        return F::OutOfRange;
    i = {StreamOffset(d.fsize), timing::kUnknownTime,
         d.fattrib & AM_DIR ? FileType::Directory : FileType::File, FileAttr(d.fattrib & 7)};
    return F::Ok;
}
} // namespace
F FatVolume::mount() noexcept {
    if (_mounted)
        return F::Ok;
    if (!_drive[0])
        return F::InvalidArgument;
    auto& busy = mounted[_drive[0] - '0'];
    if (busy)
        return F::Busy;
    auto e = result(f_mount(&_fs, _drive, 1));
    busy = _mounted = e == F::Ok;
    if (!_mounted)
        f_mount(nullptr, _drive, 0);
    return e;
}
F FatVolume::unmount() noexcept {
    if (!_mounted)
        return F::Ok;
    if (_handles)
        return F::Busy;
    auto e = result(f_mount(nullptr, _drive, 0));
    if (e == F::Ok)
        mounted[_drive[0] - '0'] = _mounted = false;
    return e;
}
F FatVolume::format(const FormatOptions& options, Bytes workspace) noexcept {
#if _USE_MKFS && !_FS_READONLY && !_MULTI_PARTITION
    if (!_drive[0] || workspace.size() < _MAX_SS || workspace.size() > UINT_MAX)
        return F::InvalidArgument;
    const auto index = _drive[0] - '0';
    if (mounted[index] || _handles)
        return F::Busy;
    using Type = FormatOptions::Type;
    BYTE mode = 0;
    switch (options.type) {
    case Type::Auto:
        mode = FM_FAT | FM_FAT32;
        break;
    case Type::Fat12Or16:
        mode = FM_FAT;
        break;
    case Type::Fat32:
        mode = FM_FAT32;
        break;
    case Type::ExFat:
#if _FS_EXFAT
        mode = FM_EXFAT;
        break;
#else
        return F::Unsupported;
#endif
    default:
        return F::InvalidArgument;
    }
    if (!options.createMbr)
        mode |= FM_SFD;
    auto cluster = options.clusterBytes;
    if (cluster && (cluster < _MAX_SS || cluster > 128u * _MAX_SS || (cluster & (cluster - 1))))
        return F::InvalidArgument;
#if _USE_LABEL
    TCHAR label[14]{_drive[0], ':'};
    if (options.label.size() > 11)
        return F::InvalidArgument;
    unsigned pos = 2;
    for (char c : options.label) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return F::InvalidArgument;
        label[pos++] = c;
    }
#else
    if (!options.label.empty())
        return F::Unsupported;
#endif
    const auto flags = disk_status(index);
    if (flags & STA_NOINIT)
        return F::NotReady;
    if (flags & STA_PROTECT)
        return F::WriteProtected;
    const auto rc =
        f_mkfs(_drive, mode, cluster, workspace.data(), static_cast<UINT>(workspace.size()));
    if (rc != FR_OK)
        return rc == FR_MKFS_ABORTED ? F::InvalidArgument : result(rc);
    auto status = mount();
    if (status != F::Ok)
        return status;
#if _USE_LABEL
    if (!options.label.empty()) {
        status = result(f_setlabel(label));
        if (status == F::Ok) {
            TCHAR check[24]{};
            status = result(f_getlabel(_drive, check, nullptr));
            if (status == F::Ok && !std::equal(label + 2, label + pos + 1, check))
                status = F::Corrupted;
        }
    }
#endif
    auto closed = unmount();
    if (status != F::Ok)
        return status;
    if (closed != F::Ok)
        return closed;
    return disk_ioctl(index, CTRL_SYNC, nullptr) == RES_OK ? F::Ok : F::IoError;
#else
    (void)options;
    (void)workspace;
    return F::Unsupported;
#endif
}
F FatVolume::path(const char* p, Native& b, bool root) const noexcept {
    if (!_mounted)
        return F::NotMounted;
    if (!p || !detail::valid(p) || (!root && !p[1]))
        return F::InvalidPath;
    std::string_view s(p);
    std::size_t n = 2, len = 0;
    b[0] = _drive[0];
    b[1] = ':';
    while (!s.empty()) {
        std::uint32_t c;
        if (!detail::decode(s, c) || c > UINT16_MAX || c < 32 || n >= std::size(b) - 1)
            return F::InvalidPath;
        if (c == '/')
            len = 0;
        else if (++len > _MAX_LFN || ((c == '.' || c == ' ') && (s.empty() || s.front() == '/')))
            return F::InvalidPath;
        b[n++] = TCHAR(c);
    }
    b[n] = 0;
    return F::Ok;
}
F FatVolume::info(VolumeInfo& i) noexcept {
    if (!_mounted)
        return F::NotMounted;
    DWORD free{};
    FATFS* fs{};
    auto e = result(f_getfree(_drive, &free, &fs));
    if (e != F::Ok)
        return e;
    auto unit = std::uint64_t(fs->csize) * _MAX_SS;
    i = {(fs->n_fatent - 2) * unit, free * unit, bool(disk_status(fs->drv) & STA_PROTECT)};
    return F::Ok;
}
F FatVolume::stat(const char* p, FileInfo& i) noexcept {
    FatVolume::Native b;
    auto e = path(p, b, true);
    if (e != F::Ok)
        return e;
    if (!p[1]) {
        i = {0, timing::kUnknownTime, FileType::Directory, {}};
        return F::Ok;
    }
    FILINFO d{};
    e = result(f_stat(b, &d));
    return e == F::Ok ? metadata(d, i) : e;
}
F FatVolume::mkdir(const char* p) noexcept {
    FatVolume::Native b;
    auto e = path(p, b);
    return e == F::Ok ? result(f_mkdir(b)) : e;
}
F FatVolume::rename(const char* p, const char* q) noexcept {
    FatVolume::Native b, c;
    auto e = path(p, b);
    if (e != F::Ok)
        return e;
    e = path(q, c);
    if (e != F::Ok)
        return e;
    FILINFO d{};
    auto r = f_stat(c, &d);
    if (r == FR_OK)
        return F::AlreadyExists;
    if (r != FR_NO_FILE && r != FR_NO_PATH)
        return result(r);
    return result(f_rename(b, c));
}
F FatVolume::remove(const char* p) noexcept {
    FatVolume::Native b;
    auto e = path(p, b);
    if (e != F::Ok)
        return e;
    e = result(f_unlink(b));
    if (e == F::AccessDenied) {
        DIR dir{};
        if (f_opendir(&dir, b) == FR_OK) {
            FILINFO d{};
            auto r = f_readdir(&dir, &d);
            f_closedir(&dir);
            if (r == FR_OK && d.fname[0])
                return F::NotEmpty;
        }
    }
    return e;
}
F FatFile::open(IVolume& v, const char* p, FileAccess a, OpenMode m) noexcept {
    if (isOpen())
        return F::Busy;
    auto h = v.fat();
    if (!h || !detail::allowed(a, m))
        return F::InvalidArgument;
    FatVolume::Native b;
    auto e = h->path(p, b);
    if (e != F::Ok)
        return e;
    FileInfo i;
    e = h->stat(p, i);
    if (e != F::Ok && e != F::NotFound)
        return e;
    constexpr BYTE modes[] = {FA_OPEN_EXISTING, FA_CREATE_NEW, FA_CREATE_ALWAYS, FA_OPEN_ALWAYS};
    e = result(f_open(&_file, b,
                      modes[int(m)] | (a == FileAccess::Read    ? FA_READ
                                       : a == FileAccess::Write ? FA_WRITE
                                                                : FA_READ | FA_WRITE)));
    if (e == F::Ok) {
        _volume = h;
        _access = a;
        ++h->_handles;
    }
    return e;
}
F FatFile::close() noexcept {
    if (!isOpen())
        return F::Ok;
    --_volume->_handles;
    _volume = nullptr;
    return result(f_close(&_file));
}
S FatFile::sync() noexcept {
    return !isOpen() ? S::NotOpen : detail::streamError(result(f_sync(&_file)));
}
Result<StreamOffset> FatFile::tell() const noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    return {S::Ok, StreamOffset(f_tell(&_file))};
}
Result<StreamOffset> FatFile::size() const noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    return {S::Ok, StreamOffset(f_size(&_file))};
}
S FatFile::seek(StreamOffset p) noexcept {
    if (!isOpen())
        return S::NotOpen;
    if (p > f_size(&_file))
        return S::OutOfRange;
    auto e = f_lseek(&_file, FSIZE_t(p));
    return e == FR_OK && f_tell(&_file) == p ? S::Ok : S::IoError;
}
F FatFile::resize(StreamOffset n) noexcept {
    if (std::uint64_t(n) > std::numeric_limits<FSIZE_t>::max())
        return F::OutOfRange;
    return detail::resizeFile(*this, _access, n, [this] { return result(f_truncate(&_file)); });
}
Result<std::size_t> FatFile::read(Bytes b) noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    if (_access == FileAccess::Write)
        return {S::AccessDenied, 0};

    std::size_t n = 0;
    while (n < b.size()) {
        UINT done = 0,
             ask = UINT(std::min<std::size_t>(std::numeric_limits<UINT>::max(), b.size() - n));
        auto e = f_read(&_file, b.data() + n, ask, &done);
        n += done;
        if (e != FR_OK)
            return {detail::streamError(result(e)), n};
        if (done < ask)
            return {S::EndOfStream, n};
    }
    return {S::Ok, n};
}
Result<std::size_t> FatFile::write(ConstBytes b) noexcept {
    if (!isOpen())
        return {S::NotOpen, 0};
    if (_access == FileAccess::Read)
        return {S::AccessDenied, 0};
    if (b.size() >
        std::min<std::uint64_t>(kMaxOffset, std::numeric_limits<FSIZE_t>::max()) - f_tell(&_file))
        return {S::Overflow, 0};
    std::size_t n = 0;
    while (n < b.size()) {
        UINT done = 0,
             ask = UINT(std::min<std::size_t>(std::numeric_limits<UINT>::max(), b.size() - n));
        auto e = f_write(&_file, b.data() + n, ask, &done);
        n += done;
        if (e != FR_OK)
            return {detail::streamError(result(e)), n};
        if (done < ask)
            return {S::NoSpace, n};
    }
    return {S::Ok, n};
}
F FatDirectory::open(IVolume& v, const char* p) noexcept {
    if (isOpen())
        return F::Busy;
    auto h = v.fat();
    if (!h)
        return F::InvalidArgument;
    FatVolume::Native b;
    auto e = h->path(p, b, true);
    if (e != F::Ok)
        return e;
    e = result(f_opendir(&_dir, b));
    if (e == F::Ok) {
        _volume = h;
        ++h->_handles;
    }
    return e;
}
F FatDirectory::close() noexcept {
    if (!isOpen())
        return F::Ok;
    --_volume->_handles;
    _volume = nullptr;
    return result(f_closedir(&_dir));
}
F FatDirectory::rewind() noexcept {
    return isOpen() ? result(f_rewinddir(&_dir)) : F::NotOpen;
}
F FatDirectory::next(DirEntry& o) noexcept {
    o = {};
    if (!isOpen())
        return F::NotOpen;
    FILINFO d{};
    do {
        auto e = result(f_readdir(&_dir, &d));
        if (e != F::Ok)
            return e;
        if (!d.fname[0])
            return F::EndOfDirectory;
    } while (d.fname[0] == '.' && (!d.fname[1] || (d.fname[1] == '.' && !d.fname[2])));
    std::size_t n = 0;
    for (auto c : d.fname) {
        if (!c)
            break;
        if (c >= 0xd800 && c <= 0xdfff)
            return F::InvalidPath;
        if (c < 128)
            _name[n++] = char(c);
        else {
            if (c >= 2048) {
                _name[n++] = char(224 | (c >> 12));
                _name[n++] = char(128 | ((c >> 6) & 63));
            } else
                _name[n++] = char(192 | (c >> 6));
            _name[n++] = char(128 | (c & 63));
        }
    }
    auto e = metadata(d, o.info);
    if (e == F::Ok)
        o.name = {_name, n};
    return e;
}
} // namespace io::fs
