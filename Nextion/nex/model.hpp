#pragma once
#include "../core/nexGateway.hpp"
#include "../core/nexNis.hpp"
#include "os.hpp"
#include "types.hpp"
#include <limits>
#include <string_view>
#include <type_traits>
namespace nex {
using View = std::string_view;
constexpr uint8_t Global = 255;
enum class Error : uint8_t {
  Ok,
  Sent,
  Disconnected,
  PageChanged,
  Timeout,
  Panel,
  Invalid,
  Overflow,
  Stopped,
  Unsafe,
  Replaced,
  Busy
};
enum class State : uint8_t { Invalid, Pending, Sent, Confirmed };
enum class Policy { Clamp, Reject, Unchecked };
template <class T> struct Result {
  T value{};
  Error error = Error::Invalid;
  explicit operator bool() const { return error == Error::Ok; }
};
struct StaticText {
  View data;
  operator View() const { return data; }
};
constexpr StaticText operator""_st(const char *p, size_t n) { return {{p, n}}; }
template <size_t N> struct String {
  static_assert(N > 0);
  char data[N]{};
  View view() const & { return View(data); }
  View view() const && = delete;
  operator View() const & { return view(); }
  operator View() const && = delete;
  bool assign(View v) {
    if (v.size() >= N || v.find(char(0)) != View::npos)
      return false;
    if (v.size())
      std::memmove(data, v.data(), v.size());
    data[v.size()] = 0;
    return true;
  }
};
template <> struct String<0> {};
namespace ext {
struct Path {
  const char *object;
  const char *property = nullptr;
  uint8_t page = Global;
  constexpr Path() : object(nullptr) {}
  constexpr Path(const char *name, const char *prop = nullptr,
                 PageId pg = Global)
      : object(name), property(prop), page(pg) {}
  constexpr Path(const char *name, Attribute prop, PageId pg = Global)
      : object(attr::isValid(prop) ? name : nullptr),
        property(attr::literal(prop).data), page(pg) {}
};
} // namespace ext
template <class T> struct Descriptor {
  using Type = T;
  ext::Path path;
};
namespace ext {
struct Wire {
  char bytes[TxFrame::MAX_PAYLOAD + Physical::TERM_COUNT]{};
  size_t used = 0;
  bool valid = true;
  Wire &add(View v) {
    if (!valid || used > TxFrame::MAX_PAYLOAD ||
        v.size() > TxFrame::MAX_PAYLOAD - used) {
      valid = false;
      return *this;
    }
    if (v.size())
      std::memcpy(bytes + used, v.data(), v.size());
    used += v.size();
    return *this;
  }
  Wire &instruction(View verb) { return add(verb).add(" "); }
  Wire &separator() {
    return add({reinterpret_cast<const char *>(Physical::FRAME_TERMINATORS),
                Physical::TERM_COUNT});
  }
  Wire &path(Path p) {
    if (!p.object || !*p.object) {
      valid = false;
      return *this;
    }
    add(p.object);
    if (p.property)
      add(".").add(p.property);
    return *this;
  }
  Wire &number(int64_t v) {
    char b[22];
    auto end = b + sizeof b, p = end;
    uint64_t n = v < 0 ? 0 - uint64_t(v) : uint64_t(v);
    do {
      *--p = char('0' + n % 10);
      n /= 10;
    } while (n);
    if (v < 0)
      *--p = '-';
    return add({p, size_t(end - p)});
  }
  Wire &quoted(View s) {
    add("\"");
    for (char c : s) {
      if (!c || uint8_t(c) == Physical::TERM_BYTE || c == '\n' || c == '\r')
        valid = false;
      if (c == '"' || c == '\\')
        add("\\");
      add({&c, 1});
    }
    return add("\"");
  }
  View view() const { return valid ? View(bytes, used) : View{}; }
};
} // namespace ext
namespace detail {
struct Mirror;
struct Reply {
  Error error = Error::Busy;
  RxFrame frame{};
};
struct RuntimeCommand {
  ext::Wire wire{};
  uint8_t page = Global, expect = 0;
  enum class Kind : uint8_t { Ordinary, Service, Navigate };
  bool strict = false;
  Kind kind = Kind::Ordinary;
  uint32_t epoch = 0, revision = 0;
  Mirror *mirror = nullptr;
  Reply *reply = nullptr;
};
} // namespace detail
template <class C> class Application;
namespace ext {
struct Port {
  template <class> friend class ::nex::Application;
  os::Mutex mutex;
  detail::Mirror *head = nullptr;
  virtual bool currentRoute(uint8_t) const = 0;
  virtual Error submit(detail::RuntimeCommand &, const void *value = nullptr) = 0;
  virtual void reject(Error) = 0;
};
} // namespace ext
namespace detail {
struct Mirror {
  ext::Port &port;
  const ext::Path path;

protected:
  template <class> friend class ::nex::Application;
  Mirror *next;
  uint16_t strictPending = 0;
  uint32_t revision = 0;
  State state = State::Invalid;
  bool known = false, dirty = false;

public:
  // Intrusive registration has no unlink. Construct before start() and keep
  // the same address until the final stop(), including across restarts.
  Mirror(ext::Port &p, ext::Path key) : port(p), path(key), next(p.head) {
    p.head = this;
  }
  Mirror(const Mirror &) = delete;

protected:
  virtual void store(const void *) = 0;
  virtual bool receive(const RxFrame &, bool) = 0;
  virtual ext::Wire encode() const = 0;
  void restore() {
    if (known) {
      dirty = true;
      ++revision;
      state = State::Pending;
    }
  }

public:
  State status() const {
    os::Lock g(port.mutex);
    return state;
  }
};
} // namespace detail
template <class T> bool decode(const RxFrame &f, T &out) {
  if constexpr (std::is_enum_v<T>) {
    uint32_t raw;
    if (!decode(f, raw) || !inDomain<T>(raw))
      return false;
    out = static_cast<T>(raw);
    return true;
  } else if constexpr (std::is_integral_v<T>) {
    uint32_t u = 0;
    for (unsigned i = 0; i < 4; i++)
      u |= uint32_t(f.payload[i]) << (8 * i);
    int64_t n = std::is_signed_v<T> ? int64_t(int32_t(u)) : int64_t(u);
    if (n < std::numeric_limits<T>::lowest() ||
        n > std::numeric_limits<T>::max())
      return false;
    out = T(n);
    return true;
  } else
    return out.assign(
        {reinterpret_cast<const char *>(f.payload), size_t(f.length - 1)});
}
template <class T> class Data : public detail::Mirror {
protected:
  T local{};
  ext::Wire format(const T &v) const {
    ext::Wire w;
    w.path(path).add("=");
    if constexpr (std::is_integral_v<T>)
      w.number(v);
    else
      w.quoted(v);
    return w;
  }
  Error change(const T &v, bool strict, bool input = false) {
    detail::RuntimeCommand c;
    c.page = path.page;
    c.mirror = this;
    c.wire = format(v);
    if (!c.wire.valid) {
      port.reject(Error::Invalid);
      return Error::Invalid;
    }
    if (strict) {
      return port.submit(c, &v);
    }
    os::Lock lock(port.mutex);
    if (!port.currentRoute(path.page))
      return Error::PageChanged;
    if (!input && known && state != State::Invalid) {
      if constexpr (std::is_integral_v<T>) {
        if (local == v)
          return Error::Ok;
      } else if (View(local) == View(v))
        return Error::Ok;
    }
    store(&v);
    dirty = !input;
    state = input ? State::Confirmed : State::Pending;
    return Error::Ok;
  }

private:
  void store(const void *v) override {
    local = *static_cast<const T *>(v);
    known = true;
    ++revision;
  }
  virtual bool inRange(const T &) const { return true; }
  bool receive(const RxFrame &f, bool publish) override {
    T tmp{};
    if (!decode(f, tmp) || !inRange(tmp) || !format(tmp).valid)
      return false;
    if (!publish || dirty)
      return true;
    store(&tmp);
    dirty = false;
    state = State::Confirmed;
    return true;
  }
  ext::Wire encode() const override { return format(local); }

public:
  using Type = T;
  using detail::Mirror::Mirror;
  T snapshot() const {
    os::Lock g(port.mutex);
    return local;
  }
};
template <class T = int32_t, int64_t Min = std::numeric_limits<T>::lowest(),
          int64_t Max = std::numeric_limits<T>::max(),
          Policy P = Policy::Reject>
class Number : public Data<T> {
  static_assert(Min <= Max && Min >= std::numeric_limits<T>::lowest() &&
                Max <= std::numeric_limits<T>::max());
  bool inRange(const T &v) const override {
    return P == Policy::Unchecked || (int64_t(v) >= Min && int64_t(v) <= Max);
  }
  template <class U> Error set(U n, bool strict, bool input = false) {
    static_assert(std::is_integral_v<U>);
    if constexpr (P != Policy::Unchecked) {
      bool high;
      if constexpr (std::is_unsigned_v<U>)
        high = Max < 0 || uint64_t(n) > uint64_t(Max);
      else
        high = int64_t(n) > Max;
      bool low = !high && int64_t(n) < Min;
      if ((high || low) && P == Policy::Reject) {
        this->port.reject(Error::Invalid);
        return Error::Invalid;
      }
      return this->change(T(high  ? Max
                            : low ? Min
                                  : int64_t(n)),
                          strict, input);
    } else
      return this->change(T(n), strict, input);
  }

public:
  using Data<T>::Data;
  template <class U> void operator=(U v) { set(v, false); }
  template <class U> Error write(U v) { return set(v, true); }
  template <class U> Error accept(U v) { return set(v, false, true); }
};
template <size_t N> class TextData : public Data<String<N>> {
  Error set(View v, bool strict, bool input = false) {
    String<N> s;
    if (!s.assign(v)) {
      this->port.reject(Error::Invalid);
      return Error::Invalid;
    }
    return this->change(s, strict, input);
  }

public:
  using Data<String<N>>::Data;
  void operator=(View v) { assign(v); }
  Error assign(View v) { return set(v, false); }
  // После возврата буфер свободен. FIFO хранит готовые байты.
  Error write(View v) { return set(v, true); }
  Error accept(View v) { return set(v, false, true); }
};
template <> class TextData<0> {
  ext::Port &port;

public:
  using Type = String<RxFrame::MAX_PAYLOAD + 1>;
  ext::Path path;
  TextData(ext::Port &p, ext::Path key) : port(p), path(key) {}
  bool belongsTo(const ext::Port &p) const { return &port == &p; }
  // После возврата буфер свободен. FIFO хранит готовые байты.
  Error write(View v) {
    detail::RuntimeCommand c;
    c.page = path.page;
    c.wire.path(path).add("=").quoted(v);
    return port.submit(c);
  }
};
} // namespace nex
