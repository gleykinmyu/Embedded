#pragma once
#include <compare>
#include <cstdint>
#include <io/stream.hpp>
namespace io {

struct Version {
    std::uint16_t major = 0;
    std::uint16_t minor = 0;
    constexpr auto operator<=>(const Version&) const = default;
};

enum class CResult : std::uint8_t {
    Ok,
    InvalidFormat,
    UnsupportedVersion,
    MissingField,
    DuplicateField,
    UnexpectedField,
    InvalidOrder,
    InvalidValue,
    Overflow,
    ValidationError,
    StreamError,
    InternalError
};

struct [[nodiscard]] CodecResult {
    CResult result = CResult::Ok;
    Status streamResult = Status::Ok;
    StreamOffset offset = 0;
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return result == CResult::Ok;
    }
};

struct NoDiagnostic {};
template<class T>
struct CodecTraits {
    using Diagnostic = NoDiagnostic;
};

// On failure discard decoded data. Caller owns external flush, sync and commit.
template<class T>
class ICodec {
public:
    using Diagnostic = typename CodecTraits<T>::Diagnostic;
    virtual ~ICodec() = default;
    [[nodiscard]] virtual CodecResult encode(IByteWriter& writer, const T& data,
                                             Diagnostic* diagnostic = nullptr) noexcept = 0;
    [[nodiscard]] virtual CodecResult decode(IByteReader& reader, T& data,
                                             Diagnostic* diagnostic = nullptr) noexcept = 0;
};
} // namespace io
