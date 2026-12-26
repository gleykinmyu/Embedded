#pragma once
#include <io/fs/fs.hpp>
namespace io::fs::detail {
template <class Shrink>
Status resizeFile(IFile &f, FileAccess access, StreamOffset n, Shrink shrink) noexcept {
    using F = Status;
    using S = io::Status;
    if (!f.isOpen())
        return F::NotOpen;
    if (access == FileAccess::Read)
        return F::AccessDenied;
    auto old = f.tell(), len = f.size();
    if (old.status != S::Ok || len.status != S::Ok)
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
            if (r.status != S::Ok || !r.value) {
                e = r.status == S::NoSpace ? F::NoSpace : F::IoError;
                break;
            }
            left -= r.value;
        }
    }
    return f.seek(std::min(old.value, n)) == S::Ok ? e : F::IoError;
}
} // namespace io::fs::detail
