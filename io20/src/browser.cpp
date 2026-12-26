#include <io/fs/browser.hpp>
namespace io::fs {
using F = Status;
F FileBrowser::peek() noexcept {
    while (!_held) {
        auto e = _dir.next(_next);
        if (e != F::Ok) {
            if (e != F::EndOfDirectory)
                _positioned = false;
            return e;
        }
        _held = !_filter || _filter->accept(_next);
    }
    return F::Ok;
}
F FileBrowser::position(std::size_t i) noexcept {
    if (!_positioned || i < _index) {
        auto e = _dir.rewind();
        if (e != F::Ok)
            return e;
        _positioned = true;
        _held = false;
        _index = 0;
    }
    while (_index < i) {
        auto e = peek();
        if (e != F::Ok)
            return e;
        _held = false;
        ++_index;
    }
    return F::Ok;
}
ScanResult FileBrowser::scan() noexcept {
    if (!isOpen())
        return {F::NotOpen, 0};
    _positioned = false;
    auto e = position(0);
    if (e != F::Ok)
        return {e, 0};
    while ((e = peek()) == F::Ok) {
        if (_index == SIZE_MAX)
            return {F::OutOfRange, _index};
        _held = false;
        ++_index;
    }
    _positioned = false;
    return {e == F::EndOfDirectory ? F::Ok : e, _index};
}
LoadResult FileBrowser::load(Range r) noexcept {
    if (!isOpen())
        return {F::NotOpen, {}, false};
    if (!r.fits(SIZE_MAX))
        return {F::OutOfRange, {}, false};
    _last = r;
    if (_valid && r.first >= _cache.first && r.end() <= _cache.end())
        return {F::Ok, r, r.end() < _cache.end() || _more};
    return fill(r);
}
LoadResult FileBrowser::fill(Range r) noexcept {
    _cache = {r.first, 0};
    _valid = _more = false;
    auto e = position(r.first);
    std::size_t used = 0;
    while (e == F::Ok && (e = peek()) == F::Ok) {
        _more = true;
        if (_cache.count == r.count)
            break;
        auto n = _next.name.size();
        if (_cache.count == _entries.size() || n > _names.size() - used) {
            e = F::NoSpace;
            break;
        }
        _entries[_cache.count++] = {_next.info, {used, n}};
        std::memcpy(_names.data() + used, _next.name.data(), n);
        used += n;
        _held = _more = false;
        ++_index;
    }
    if (e == F::EndOfDirectory)
        e = F::Ok;
    _valid = e == F::Ok || e == F::NoSpace;
    return {e, _cache, _more};
}
} // namespace io::fs
