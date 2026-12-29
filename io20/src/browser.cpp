#include <cstring>
#include <io/fs/browser.hpp>
namespace io::fs {

Status FileBrowser::peek() noexcept {
    while (!_held) {
        auto status = _dir.next(_next);
        if (status != Status::Ok) {
            if (status != Status::EndOfDirectory)
                _positioned = false;
            return status;
        }
        _held = !_filter || _filter->accept(_next);
    }
    return Status::Ok;
}

Status FileBrowser::position(std::size_t targetIndex) noexcept {
    if (!_positioned || targetIndex < _index) {
        auto status = _dir.rewind();
        if (status != Status::Ok)
            return status;
        _positioned = true;
        _held = false;
        _index = 0;
    }
    while (_index < targetIndex) {
        auto status = peek();
        if (status != Status::Ok)
            return status;
        _held = false;
        ++_index;
    }
    return Status::Ok;
}

ScanResult FileBrowser::scan() noexcept {
    if (!isOpen())
        return {Status::NotOpen, 0};
    _positioned = false;
    auto status = position(0);
    if (status != Status::Ok)
        return {status, 0};
    while ((status = peek()) == Status::Ok) {
        if (_index == SIZE_MAX)
            return {Status::OutOfRange, _index};
        _held = false;
        ++_index;
    }
    _positioned = false;
    return {status == Status::EndOfDirectory ? Status::Ok : status, _index};
}

LoadResult FileBrowser::load(Range requested) noexcept {
    if (!isOpen())
        return {Status::NotOpen, {}, false};
    if (!requested.fits(SIZE_MAX))
        return {Status::OutOfRange, {}, false};
    _last = requested;
    if (_valid && requested.first >= _cache.first && requested.end() <= _cache.end())
        return {Status::Ok, requested, requested.end() < _cache.end() || _more};
    return fill(requested);
}

LoadResult FileBrowser::fill(Range requested) noexcept {
    _cache = {requested.first, 0};
    _valid = _more = false;
    auto status = position(requested.first);
    std::size_t nameBytesUsed = 0;
    while (status == Status::Ok) {
        status = peek();
        if (status != Status::Ok)
            break;
        _more = true;
        if (_cache.count == requested.count)
            break;
        const auto nameSize = _next.name.size();
        if (_cache.count == _entries.size() || nameSize > _names.size() - nameBytesUsed) {
            status = Status::NoSpace;
            break;
        }
        _entries[_cache.count++] = {_next.info, {nameBytesUsed, nameSize}};
        std::memcpy(_names.data() + nameBytesUsed, _next.name.data(), nameSize);
        nameBytesUsed += nameSize;
        _held = _more = false;
        ++_index;
    }
    if (status == Status::EndOfDirectory)
        status = Status::Ok;
    _valid = status == Status::Ok || status == Status::NoSpace;
    return {status, _cache, _more};
}
} // namespace io::fs
