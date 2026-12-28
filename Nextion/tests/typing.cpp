#include "panel.hpp"
#include "nex/components.hpp"
using namespace nex;
enum class Page : uint8_t { Main = 4, Settings = 6 };
enum class Control : uint8_t { Reset = 2 };
template <> struct nex::IdTag<Page> {
  using type = PageTag;
};
template <> struct nex::IdTag<Control> {
  using type = ComponentTag;
};
static_assert(sizeof(PageId) == 1 && sizeof(ComponentId) == 1);
static_assert(!std::is_convertible_v<Control, PageId> &&
              !std::is_convertible_v<Page, ComponentId>);
static_assert(!std::is_convertible_v<TouchState, ComponentId>);
static_assert(!std::is_invocable_v<decltype(&Numeric<>::setFormat), Numeric<> &,
                                   ComboMarker>);
static_assert(!std::is_invocable_v<decltype(&ComboBox<>::setDirection),
                                   ComboBox<> &, ScrollDirection>);
static_assert(uint8_t(EventKind::Touch) == 0x65 &&
              uint8_t(EventKind::Coordinates) == 0x67 &&
              uint8_t(EventKind::SleepCoordinates) == 0x68);
static_assert(uint8_t(FileCrc::Modbus) == 1 && uint8_t(FileCrc::Crc32) == 10 &&
              !validCrc(FileCrc(2)));
struct Screen : Ui {
  std::atomic<int> releases{0};
  Button<16> *reset = nullptr;
  void touch(const Event &e) {
    if (reset->released(e))
      ++releases;
  }
  void onEvent(const Event &e) override {
    EventMap<Route<EventKind::Touch, Page::Main, Control::Reset,
                   &Screen::touch>>::dispatch(*this, e);
  }
};
int main() {
  Panel p;
  Screen ui;
  Application<> app(p, ui, Panel::idle);
  Button<16> reset(app, "b0", Page::Main, Control::Reset);
  ui.reset = &reset;
  Numeric<> num(app, "n0", Page::Main);
  ComboBox<> combo(app, "cb", Page::Main);
  ScrollText<16> ticker(app, "st", Page::Main);
  SlidingText<16> slide(app, "sl", Page::Main);
  Waveform graph(app, "w", Page::Main, 5);
  REQUIRE(std::string(reset.key(Attribute::Foreground).property) == "pco");
  REQUIRE(!ext::Wire{}.path(reset.key(Attribute::Count)).valid);
  Event e{EventKind::Touch, 4, 2, 1};
  REQUIRE(reset.released(e) && e.touchState() == TouchState::Release);
  e.bytes[0] = 1;
  REQUIRE(reset.pressed(e) && !reset.released(e));
  e.bytes[0] = 2;
  REQUIRE(e.touchState() == TouchState::LongPress && reset.longPressed(e));
  REQUIRE(!reset.released(e) && !reset.pressed(e));
  TxFrame tx{};
  REQUIRE(!cmd::Component::click(CompRef{"b0"}, TouchState::LongPress).serialize(tx));
  for (unsigned state = 0; state < 256; ++state) {
    for (bool extended : {false, true}) {
      for (unsigned header : {0x65u, 0x67u, 0x68u}) {
        RxFramer parser;
        parser.appendByte(header, extended);
        for (unsigned i = 0; i < (header == 0x65 ? 2u : 4u); ++i)
          parser.appendByte(1, extended);
        parser.appendByte(state, extended);
        parser.appendByte(255, extended);
        parser.appendByte(255, extended);
        const bool valid = state <= (extended && header == 0x65 ? 2u : 1u);
        REQUIRE(parser.appendByte(255, extended) == valid);
        REQUIRE(parser.takeError() == (valid ? RxFramer::Error::None : RxFramer::Error::Malformed));
      }
    }
  }
  e.bytes[0] = 3;
  REQUIRE(!e.touchState() && !reset.pressed(e));
  e.bytes[0] = 0;
  e.length = 0;
  REQUIRE(!e.touchState() && !reset.released(e));
  e.length = 5;
  for (auto code : {EventKind::Coordinates, EventKind::SleepCoordinates}) {
    e.kind = code;
    e.bytes[4] = 1;
    REQUIRE(e.touchState() == TouchState::Press && !reset.pressed(e));
    e.bytes[4] = 2;
    REQUIRE(!e.touchState());
  }
  e.kind = EventKind::User;
  e.length = 1;
  REQUIRE(!e.touchState() && !reset.released(e));
  app.start();
  until([&] { return app.pagePrepared(Page::Main); });
  REQUIRE(app.readAckMode().value == int(BkCmd::Always));
  REQUIRE(p.count("get bkcmd") == 2); // handshake and explicit worker GET
  p.inject({0x65, 4, 1, 0});
  p.inject({0x65, 4, 2, 1});
  p.inject({0x65, 4, 2, 0});
  until([&] { return ui.releases == 1; });
  auto check = [&](auto d, auto expected, const char *cmd) {
    auto r = app.get(d);
    REQUIRE(r && r.value == expected && p.count(cmd) == 1);
  };
  REQUIRE(num.setFormat(NumFormat(3)) == Error::Invalid);
  REQUIRE(num.setFormat(NumFormat::Hex) == Error::Ok);
  check(num.format(), NumFormat::Hex, "n0.format=2");
  REQUIRE(!p.count("n0.format=3"));
  REQUIRE(app.command("n0.format=258") == Error::Ok);
  REQUIRE(app.get(num.format()).error == Error::Invalid);
  REQUIRE(reset.setHorizontalAlignment(HAlign::Center) == Error::Ok);
  check(reset.horizontalAlignment(), HAlign::Center, "b0.xcen=1");
  REQUIRE(reset.setVerticalAlignment(VAlign::Top) == Error::Ok);
  check(reset.verticalAlignment(), VAlign::Top, "b0.ycen=0");
  REQUIRE(combo.setDirection(ComboExpandDirection::Down) == Error::Ok);
  check(combo.direction(), ComboExpandDirection::Down, "cb.dir=1");
  REQUIRE(combo.setMarker(ComboMarker::Triangle) == Error::Ok);
  check(combo.marker(), ComboMarker::Triangle, "cb.mode=1");
  REQUIRE(ticker.setScrollDirection(ScrollDirection::RightToLeft) == Error::Ok);
  check(ticker.direction(), ScrollDirection::RightToLeft, "st.dir=1");
  for (int32_t y : {-32, -1, 0, 70, 102, 32767}) {
    REQUIRE(slide.offset.write(y) == Error::Ok);
    auto actual = app.get(slide.offset);
    REQUIRE(actual && actual.value == y);
  }
  REQUIRE(slide.setShowProgressBar(ShowProgressBar::Continuous) == Error::Ok);
  check(slide.progressMode(), ShowProgressBar::Continuous, "sl.left=2");
  REQUIRE(graph.clear(WaveChannel::Ch2) == Error::Ok);
  until([&] { return p.count("cle 5,2"); });
  REQUIRE(app.navigate(Page::Settings) == Error::Ok);
  until([&] { return app.pagePrepared(Page::Settings); });
  app.stop();
}
