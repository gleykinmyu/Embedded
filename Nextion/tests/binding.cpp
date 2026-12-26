#include "v1/binding.hpp"
#include "panel.hpp"
using namespace nex::v1;
struct Profile : Config {
  static constexpr unsigned refreshMs = 15;
};
struct Screen : Ui {
  Application<Profile> app;
  Number<> manual{app, {"sys0"}}, bound{app, {"sys1"}};
  Text<16> label{app, "label", 4};
  std::atomic<int> model{7};
  explicit Screen(Panel &p) : app(p, *this, Panel::idle) {}
  int read() const { return model.load(); }
  static TextData<16> &target(Screen &s) { return s.label.text; }
  View caption() const { return read() == 7 ? "first" : "changed"; }
  using Map = BindingMap<Binding<&Screen::bound, &Screen::read>,
                         Binding<&Screen::target, &Screen::caption>>;
  void onRefresh(uint8_t p) override {
    if (p != 4)
      return;
    manual = read();
    Map::refresh(*this);
  }
};
static_assert(std::is_empty_v<Screen::Map> && std::is_empty_v<BindingMap<>>);
int main() {
  Panel p;
  Screen s(p);
  s.app.start();
  until([&] {
    return p.count("sys0=7") && p.count("sys1=7") &&
           p.count("label.txt=\"first\"");
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  REQUIRE(p.count("sys0=7") == 1 && p.count("sys1=7") == 1);
  s.model = 22;
  until([&] {
    return p.count("sys0=22") && p.count("sys1=22") &&
           p.count("label.txt=\"changed\"");
  });
  REQUIRE(s.bound.snapshot() == s.manual.snapshot());
  p.inject({102, 3});
  until([&] { return s.app.pagePrepared(3); });
  p.inject({102, 4});
  until([&] { return p.count("label.txt=\"changed\"") == 2; });
  REQUIRE(p.count("sys0=22") == 1 && p.count("sys1=22") == 1);
  s.app.stop();
}
