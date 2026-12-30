#include "nex.hpp"
#include "tests/panel.hpp"
using namespace nex;

struct Profile : Config {
  static constexpr bool gestures = true;
};

struct Screen : Ui {
  Application<Profile> app;
  Button<16> number;
  Text<24> position;
  Text<8> jog;
  std::atomic<bool> selected{}, settings{};

  explicit Screen(Panel &panel)
      : app(panel, *this, Panel::idle), number(app, "b0", 4, 2),
        position(app, "t0", 4, 3), jog(app, "t1", 4, 7) {}

  void onEvent(const Event &e) override {
    auto axis = touchGroup(number, position, jog);
    if (axis.shortPressed(e))
      selected = true;
    if (axis.longPressed(e))
      settings = true;
  }
};

int main() {
  Panel panel;
  Screen screen(panel);
  auto &app = screen.app;
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  panel.inject({0x65, 4, 3, 1});
  panel.inject({0x65, 4, 3, 0});
  until([&] { return screen.selected.load(); });
  REQUIRE(!screen.settings);
  REQUIRE(app.stop() == Error::Ok);
}
