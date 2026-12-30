#pragma once
#include <cstdint>
namespace nex::detail {
// One physical contact per display. Time is sampled by the protocol task.
enum class Action : uint8_t { None, Short, Long, End, Cancel, Pair };
template <class C> struct Hold {
  uint32_t start{};
  uint8_t origin{};
  bool active : 1 = false, fired : 1 = false;
  void clear() { active = fired = false; }
  Action input(uint8_t id, uint8_t state, uint32_t now) {
    if (!active) {
      if (state == 1) {
        active = true;
        origin = id;
        start = now;
        fired = false;
      }
      return Action::None;
    }
    active = false;
    if (id != origin || state != 0)
      return Action::Cancel;
    if (fired)
      return Action::End;
    return now - start >= C::longPressMs ? Action::Pair : Action::Short;
  }
  Action poll(uint32_t now) {
    if (!active || fired || now - start < C::longPressMs + C::gestureGraceMs)
      return Action::None;
    fired = true;
    return Action::Long;
  }
};
} // namespace nex::detail
