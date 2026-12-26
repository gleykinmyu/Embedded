#pragma once
#include "v1/components.hpp"

namespace suite {
inline nex::v1::Error drawStatus(nex::v1::Canvas &canvas, nex::v1::View value,
                                 int16_t top = 440, uint16_t width = 800) {
  using namespace nex::v1;
  constexpr TextStyle style{
      0, Color{65535}, HAlign::Center, VAlign::Center, Background::Solid, 0};
  return canvas.text({0, top}, width, 40, value, style);
}
} // namespace suite
