#pragma once
#if (defined(_MSVC_LANG) ? _MSVC_LANG : __cplusplus) < 202002L
#error "Nextion requires C++20. For C++17 use nextion-v1.0.0-rc3."
#endif
#include <cstddef>
#include <cstdint>
#include <serial/port.hpp>

namespace nex::wire {
using Port = serial::IPort;
// Keep the numeric diagnostic codes of v1.
enum class Status : uint8_t { OK, OverFlowRX, DataError };
inline const char *name(Status s) noexcept {
  switch (s) {
  case Status::OK:
    return "OK";
  case Status::OverFlowRX:
    return "OverFlowRX";
  case Status::DataError:
    return "DataError";
  }
  return "?";
}
inline Status translate(io::Status r) noexcept {
  if (r == io::Status::Ok || r == io::Status::WouldBlock)
    return Status::OK;
  return r == io::Status::Overflow ? Status::OverFlowRX : Status::DataError;
}
inline Status status(Port &p) noexcept {
  return translate(p.status().result());
}
inline void clear(Port &p) noexcept { (void)p.takeErrors(); }
inline bool discardRx(Port &p) noexcept {
  return p.discardRx() == io::Status::Ok;
}
inline bool discardTx(Port &p) noexcept {
  return p.discardTx() == io::Status::Ok;
}
inline bool open(Port &p, uint32_t baud) noexcept {
  return (p.isOpen() ? p.setBaud(baud) : p.open({.baud = baud})) ==
         io::Status::Ok;
}
inline bool idle(Port &p) noexcept { return p.txIdle(); }
struct Progress {
  std::size_t count{};
  Status error{};
  bool blocked{};
  bool failed() const noexcept { return error != Status::OK; }
};
[[nodiscard]] inline Progress read(Port &p, uint8_t *data,
                                   std::size_t n) noexcept {
  if (!n)
    return {};
  auto r = p.read({data, n});
  if (r.value > n)
    return {0, Status::DataError};
  return {r.value, translate(r.status), r.status == io::Status::WouldBlock};
}
[[nodiscard]] inline Progress write(Port &p, const uint8_t *data,
                                    std::size_t n) noexcept {
  auto r = p.write({data, n});
  if (r.value > n)
    return {0, Status::DataError};
  return {r.value, translate(r.status), r.status == io::Status::WouldBlock};
}
} // namespace nex::wire
