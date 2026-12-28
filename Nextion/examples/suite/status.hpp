#pragma once
#include "nex/components.hpp"

namespace suite {
inline nex::Error drawStatus(nex::Canvas &canvas, nex::View value,
                                 int16_t top = 440, uint16_t width = 800) {
  using namespace nex;
  constexpr TextStyle style{
      0, Color{65535}, HAlign::Center, VAlign::Center, Background::Solid, 0};
  return canvas.text({0, top}, width, 40, value, style);
}
} // namespace suite
