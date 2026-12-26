#pragma once
#include <io/fs.hpp>
namespace io::detail {
template <class Shrink>
FResult resizeFile(IFile &f, FileAccess access, StreamOffset n, Shrink shrink) noexcept {
    using F = FResult;
    using S = SResult;
    if (!f.isOpen())
        return F::NotOpen;
    if (access == FileAccess::Read)
        return F::AccessDenied;
    auto old = f.tell(), len = f.size();
    if (old.result != S::Ok || len.result != S::Ok)
        return F::IoError;
    if (n == len.value)
        return F::Ok;
    if (f.seek(std::min(n, len.value)) != S::Ok)
        return F::IoError;
    F e = F::Ok;
    if (n < len.value)
        e = shrink();
    else {
        static constexpr std::uint8_t zeros[256]{};
        for (auto left = n - len.value; left;) {
            auto r = f.write(ConstBytes(zeros, std::min<std::uint64_t>(left, sizeof zeros)));
            if (r.result != S::Ok || !r.count) {
                e = r.result == S::NoSpace ? F::NoSpace : F::IoError;
                break;
            }
            left -= r.count;
        }
    }
    return f.seek(std::min(old.value, n)) == S::Ok ? e : F::IoError;
}
} // namespace io::detail
