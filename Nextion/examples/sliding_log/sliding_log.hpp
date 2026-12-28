#pragma once
#include <mem/array.hpp>
#include <nex/components.hpp>

namespace example {
// One owner (UI task). The panel gets a bounded snapshot, so a failed
// submission can be retried without duplicating any lines.
template<size_t Rows = 3, size_t Width = 20>
class SlidingLog : public nex::SlidingText<0> {
  static_assert(Rows > 0 && Width > 0);
  struct Line {
    char bytes[Width]{};
    size_t used = 0;
  };
  static constexpr auto storage() {
    return mem::makeArray<Rows>([](size_t) { return Line{}; });
  }
  decltype(storage()) lines = storage();
  size_t first = 0, count = 0, lost = 0;
  bool pin = false, follow = true, dirty = false, sampling = false;
  uint32_t releasedAt = 0;

public:
  using nex::SlidingText<0>::SlidingText;
  size_t overwritten() const { return lost; }
  bool following() const { return follow; }

  nex::Error push(nex::View line) {
    if (line.size() > Width) return nex::Error::Overflow;
    for (unsigned char c : line)
      if (c < 32 || c == 255) return nex::Error::Invalid;
    if (count == Rows) {
      first = (first + 1) % Rows;
      --count;
      ++lost;
    }
    auto &slot = lines[(first + count++) % Rows];
    slot.used = line.size();
    if (slot.used) std::memcpy(slot.bytes, line.data(), slot.used);
    dirty = true;
    return nex::Error::Ok;
  }

  void touch(const nex::Event &e, uint32_t now) {
    if (pressed(e)) follow = sampling = false;
    if (released(e)) {
      follow = false;
      sampling = true;
      releasedAt = now;
    }
  }
  void resume() { sampling = pin = false; follow = dirty = true; }

  // Call periodically, including after release. Use the same task for touch().
  template<class App> nex::Error tick(App &app, uint32_t now) {
    if (sampling && uint32_t(now - releasedAt) >= 120) {
      releasedAt = now;
      auto y = app.get(offset);
      if (!y) return y.error;
      auto end = app.get(maximum());
      if (!end) return end.error;
      sampling = false;
      if (y.value >= 0 && int64_t(y.value) + 48 >= end.value) resume();
    }
    if (!follow) return nex::Error::Ok;
    // A one-slot FIFO may have accepted the text but not the scroll command.
    if (pin) {
      auto result = offset.write(uint16_t{32767});
      if (result == nex::Error::Ok) pin = false;
      return result;
    }
    if (!dirty) return nex::Error::Ok;
    nex::ext::Wire frame;
    frame.path(key(nex::Attribute::Text)).add("=\"");
    for (size_t i = 0; i < count; ++i) {
      if (i) frame.add("\\r");
      const auto &slot = lines[(first + i) % Rows];
      for (char c : nex::View(slot.bytes, slot.used)) {
        if (c == '"' || c == '\\') frame.add("\\");
        frame.add({&c, 1});
      }
    }
    frame.add("\"");
    if (!frame.valid) return nex::Error::Overflow;
    auto result = send(frame);
    if (result != nex::Error::Ok) return result;
    dirty = false;
    result = offset.write(uint16_t{32767});
    pin = result != nex::Error::Ok;
    return result;
  }
};
} // namespace example
