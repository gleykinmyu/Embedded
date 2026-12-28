#pragma once
#include "sliding_log.hpp"

namespace example {
struct Recorder final : nex::ext::Port {
  nex::ext::Wire last;
  unsigned calls = 0, fail = 0;
  bool currentRoute(uint8_t) const override { return true; }
  nex::Error submit(nex::detail::RuntimeCommand &c, const void *) override {
    if (++calls == fail) return nex::Error::Busy;
    if (c.wire.view().find(".txt=") != nex::View::npos) last = c.wire;
    return nex::Error::Ok;
  }
  void reject(nex::Error) override {}
  uint16_t y = 0;
  nex::Result<uint16_t> get(nex::Number<uint16_t>&) { return {y, nex::Error::Ok}; }
  nex::Result<uint16_t> get(nex::Descriptor<uint16_t>) { return {200, nex::Error::Ok}; }
};

inline bool checkLog() {
  using nex::Error;
  Recorder port;
  SlidingLog<2, 8> log(port, "sl0", 4, 2);
  if (log.push("123456789") != Error::Overflow ||
      log.push("x\n") != Error::Invalid || log.push("first") != Error::Ok ||
      log.push("a\"b") != Error::Ok || log.push("c\\d") != Error::Ok ||
      log.overwritten() != 1) return false;
  port.fail = 2;
  if (log.tick(port, 0) != Error::Busy || log.tick(port, 1) != Error::Ok ||
      port.last.view() != "sl0.txt=\"a\\\"b\\rc\\\\d\"") return false;
  nex::Event e{};
  e.kind = nex::EventKind::Touch;
  e.page = 4; e.component = 2; e.length = 1;
  e.bytes[0] = uint8_t(nex::TouchState::Press);
  log.touch(e, 2);
  log.push("new");
  if (log.following() || log.tick(port, 3) != Error::Ok || port.calls != 3) return false;
  e.bytes[0] = uint8_t(nex::TouchState::Release);
  log.touch(e, 4);
  if (log.tick(port, 124) != Error::Ok || log.following()) return false;
  port.y = 152;
  log.touch(e, UINT32_MAX - 50);
  if (log.tick(port, 68) != Error::Ok || log.following()) return false;
  return log.tick(port, 69) == Error::Ok && log.following() &&
         port.calls == 5 && port.last.view() == "sl0.txt=\"c\\\\d\\rnew\"";
}
} // namespace example
