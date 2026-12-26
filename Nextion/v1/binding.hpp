#pragma once
#include "components.hpp"

namespace nex::v1 {
// Accessors are functions or member pointers. No runtime table or subscription.
template <auto Target, auto Read> struct Binding {
  template <class Screen> static void refresh(Screen &screen) {
    auto &attribute = access<Target>(screen);
    attribute = access<Read>(screen);
  }

private:
  template <auto Member, class Screen>
  static decltype(auto) access(Screen &screen) {
    if constexpr (std::is_member_object_pointer_v<decltype(Member)>)
      return (screen.*Member);
    else if constexpr (std::is_member_function_pointer_v<decltype(Member)>)
      return (screen.*Member)();
    else
      return Member(screen);
  }
};
template <class... Entries> struct BindingMap {
  template <class Screen> static void refresh(Screen &screen) {
    (Entries::refresh(screen), ...);
  }
};
} // namespace nex::v1
