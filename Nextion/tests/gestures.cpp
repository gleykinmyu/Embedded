#include "nex.hpp"
#include "panel.hpp"
using namespace nex;
struct Profile : Config {
  static constexpr bool gestures = true;
};
template <unsigned Id> struct Widget {
  static constexpr unsigned page = 4, id = Id, kind = 0;
};
constexpr auto group = touchGroup(Widget<0>{}, Widget<43>{}, Widget<251>{});
static_assert(sizeof(group) == 6);
struct Recorder : Ui {
  std::atomic<unsigned> count{};
  Event events[16]{};
  void onEvent(const Event &e) override {
    REQUIRE(group.matches(e));
    auto i = count.load();
    REQUIRE(i < 16);
    events[i] = e;
    count.store(i + 1);
  }
};
int main() {
  using detail::Action;
  for (uint32_t t : {0u, 0xffffff00u})
    for (unsigned d = 0; d <= 1600; ++d)
      for (bool poll : {false, true})
        for (bool same : {true, false}) {
          detail::Hold<Profile> h;
          REQUIRE(h.input(7, 1, t) == Action::None && h.active);
          if (poll)
            REQUIRE(h.poll(t + d) == (d >= 820 ? Action::Long : Action::None));
          auto a = h.input(same ? 7 : 8, 0, t + d);
          REQUIRE(a == (!same              ? Action::Cancel
                        : d < 800          ? Action::Short
                        : poll && d >= 820 ? Action::End
                                           : Action::Pair));
          REQUIRE(!h.active && h.input(7, 0, t + d) == Action::None &&
                  h.poll(t + 2000) == Action::None);
        }
  Panel panel;
  Recorder ui;
  Application<Profile> app(panel, ui, Panel::idle);
  Text<8> text(app, "t0", 4, 43);
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  auto send = [&](uint8_t id, uint8_t state) {
    panel.inject({0x65, 4, id, state});
  };
  auto wait = [&](unsigned n) { until([&] { return ui.count >= n; }); };
  auto &e = ui.events;
  send(43, 1);
  send(43, 0);
  wait(3);
  REQUIRE(group.pressed(e[0]) && group.released(e[1]) &&
          group.shortPressed(e[2]));
  REQUIRE(text.shortPressed(e[2]) && !e[2].isRelease() && !e[2].touchState());
  for (int i = 0; i < 3; i++)
    for (unsigned j = 1; j < sizeof(e[i].bytes); j++)
      REQUIRE(!e[i].bytes[j]);
  send(0, 1);
  send(251, 0);
  wait(6);
  REQUIRE(group.cancelled(e[5]) && e[5].component == 0);
  send(43, 1);
  wait(8);
  REQUIRE(group.longPressed(e[7]) && text.longPressed(e[7]));
  send(43, 0);
  wait(10);
  REQUIRE(group.released(e[8]) && group.longReleased(e[9]) &&
          text.longReleased(e[9]));
  send(43, 1);
  wait(11);
  app.cancelGesture();
  send(43, 0);
  send(251, 1);
  send(251, 0);
  wait(15);
  REQUIRE(group.released(e[11]) && group.pressed(e[12]) &&
          group.shortPressed(e[14]));
  REQUIRE(app.stop() == Error::Ok);
}
