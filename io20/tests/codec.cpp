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
template <> struct io::CodecTraits<Pair> {
  using Diagnostic = Detail;
};
static_assert(std::is_same_v<ICodec<int>::Diagnostic, NoDiagnostic>);
template <class T>
constexpr bool kExplicit =
    std::is_aggregate_v<T> && !std::is_convertible_v<T, bool>;
static_assert(kExplicit<TResult> && kExplicit<SvResult> &&
              kExplicit<CodecResult>);
static_assert(CodecResult{} && SvResult{SResult::Ok, 1} &&
              !TResult{SResult::NoSpace, 1});
static_assert(Version{1, 0} < Version{1, 1});
template <class T> struct Example final : ICodec<T> {
  using D = typename ICodec<T>::Diagnostic;
  static CodecResult finish(TResult r, D *d) noexcept {
    if constexpr (std::is_same_v<D, Detail>)
      if (d)
        d->called = true;
    if (r && r.count == 2)
      return {CResult::Ok, SResult::Ok, 2};
    return {CResult::StreamError, r.result, StreamOffset(r.count)};
  }
  CodecResult encode(IByteWriter &w, const T &t,
                     D *d = nullptr) noexcept override {
    return finish(w.write(t.bytes), d);
  }
  CodecResult decode(IByteReader &r, T &t, D *d = nullptr) noexcept override {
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
  assert(m.seek(0) == SResult::Ok);
  Example<Pair> codec;
  ICodec<Pair> &api = codec;
  Pair p{};
  Detail detail{};
  if (api.decode(m, p, &detail))
    assert(detail.called && p.bytes[1] == 3);
  else
    assert(false);
  MemoryStream tiny({buf, 1}, 0);
  auto w = api.encode(tiny, p);
  assert(!w && w.streamResult == SResult::NoSpace && w.offset == 1);
  assert(tiny.seek(0) == SResult::Ok);
  auto r = codec.decode(tiny, p);
  assert(!r && r.streamResult == SResult::EndOfStream && r.offset == 1);
}
