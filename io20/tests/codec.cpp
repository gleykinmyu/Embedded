#include <cassert>
#include <io/codec.hpp>
#include <type_traits>
using namespace io;
struct Pair {
    std::uint8_t bytes[2];
};
struct Detail {
    bool called;
};
template<>
struct io::CodecTraits<Pair> {
    using Diagnostic = Detail;
};
static_assert(std::is_same_v<ICodec<int>::Diagnostic, NoDiagnostic>);
template<class T>
constexpr bool kExplicit =
    requires(T value) { static_cast<bool>(value); } && !std::is_convertible_v<T, bool>;
static_assert(std::is_aggregate_v<CodecResult>);
static_assert(!std::is_default_constructible_v<Result<std::size_t>>);
static_assert(!std::is_default_constructible_v<Result<StreamOffset>>);
static_assert(kExplicit<Result<std::size_t>> && kExplicit<Result<StreamOffset>> &&
              kExplicit<CodecResult>);
static_assert(CodecResult{} && Result<StreamOffset>{Status::Ok, 1} &&
              !Result<std::size_t>{Status::NoSpace, 1});
static_assert(Version{1, 0} < Version{1, 1});
template<class T>
struct Example final : ICodec<T> {
    using D = typename ICodec<T>::Diagnostic;
    static CodecResult finish(Result<std::size_t> r, D* d) noexcept {
        if constexpr (std::is_same_v<D, Detail>)
            if (d)
                d->called = true;
        if (r && r.value == 2)
            return {CResult::Ok, Status::Ok, 2};
        return {CResult::StreamError, r.status, StreamOffset(r.value)};
    }
    CodecResult encode(IByteWriter& w, const T& t, D* d = nullptr) noexcept override {
        return finish(w.write(t.bytes), d);
    }
    CodecResult decode(IByteReader& r, T& t, D* d = nullptr) noexcept override {
        return finish(r.read(t.bytes), d);
    }
};
struct Plain {
    std::uint8_t bytes[2];
};
int main() {
    std::uint8_t buf[2]{};
    MemoryStream m(buf, 0);
    Example<Plain> plain;
    assert(plain.encode(m, {{2, 3}}));
    assert(m.seek(0) == Status::Ok);
    Example<Pair> codec;
    ICodec<Pair>& api = codec;
    Pair p{};
    Detail detail{};
    if (api.decode(m, p, &detail))
        assert(detail.called && p.bytes[1] == 3);
    else
        assert(false);
    MemoryStream tiny({buf, 1}, 0);
    auto w = api.encode(tiny, p);
    assert(!w && w.streamResult == Status::NoSpace && w.offset == 1);
    assert(tiny.seek(0) == Status::Ok);
    auto r = codec.decode(tiny, p);
    assert(!r && r.streamResult == Status::EndOfStream && r.offset == 1);
}
