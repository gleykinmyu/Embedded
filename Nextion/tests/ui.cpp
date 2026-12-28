#include "examples/suite/status.hpp"
#include "panel.hpp"
#include "nex/components.hpp"
using namespace nex;
using App = Application<>;
struct Screen : Ui {
  std::atomic<int> touched{0}, replaced{0}, closed{0}, lost{0};
  Dialog<App, 32> *dialog = nullptr;
  void clicked(const Event &) { ++touched; }
  void onEvent(const Event &e) override {
    EventMap<Route<EventKind::Touch, 4, 2, &Screen::clicked>>::dispatch(*this,
                                                                        e);
  }
  void onDisconnect() override { dialog->close(Error::Disconnected); }
  static void result(void *p, Error e) {
    auto &s = *static_cast<Screen *>(p);
    if (e == Error::Replaced)
      ++s.replaced;
    if (e == Error::Ok && ++s.closed == 1)
      s.dialog->open("again", result, p);
    if (e == Error::Disconnected)
      ++s.lost;
  }
  static void open(void *p) {
    auto &d = *static_cast<Screen *>(p)->dialog;
    d.open("one", result, p);
    d.update("changed");
    d.open("two", result, p);
  }
};
template <class B, class S, class T, class L> void sizes() {
  struct Page {
    B b;
    S s;
    T t;
    L l;
  };
  printf("button=%zu slider=%zu text=%zu list=%zu page=%zu align=%zu\n",
         sizeof(B), sizeof(S), sizeof(T), sizeof(L), sizeof(Page),
         alignof(Page));
}
int main() {
  Event touch{};
  touch.kind = EventKind::Touch;
  REQUIRE(!touch.isRelease());
  touch.length = 1;
  REQUIRE(touch.isRelease() && !touch.isPress());
  touch.bytes[0] = 1;
  REQUIRE(touch.isPress() && !touch.isRelease());
  touch.kind = EventKind::User;
  REQUIRE(!touch.isPress());
  static_assert(sizeof(Point) == 4);
  constexpr uint8_t extremes[] = {0x00, 0x80, 0xff, 0x7f};
  constexpr auto point = Point::fromDrag(extremes);
  static_assert(point.x == -32768 && point.y == 32767);
  constexpr uint8_t negative[] = {0xff, 0xff, 0xde, 0xff};
  static_assert(Point::fromDrag(negative).x == -1 &&
                Point::fromDrag(negative).y == -34);

  sizes<Button<16>, Slider<>, Text<16>, ListSelect<>>();
  // A waveform write may include two complete instructions in one buffer.
  struct Stream : Panel {
    void execute(std::string s) override {
      if (s == "add 2,3,255") {
        log.push_back(s); // NX4827P043 may omit ACK for a sample.
        return;
      }
      auto sep = s.find(std::string(3, char(255)));
      if (sep == s.npos)
        return Panel::execute(s);
      execute(s.substr(0, sep));
      execute(s.substr(sep + 3));
    }
  } p;
  Screen ui;
  App app(p, ui, Panel::idle);
  Slider<> slider(app, "h0", 4);
  Button<16, Image> b(app, "b0", 4, 2);
  Text<> message(app, "message", 6);
  Dialog<App, 32> dialog(app, message.text, 6);
  ui.dialog = &dialog;
  static_assert(
      !std::is_invocable_v<decltype(&Button<16, Image>::setBackground),
                           Button<16, Image> &, Color>);
  Number<uint8_t, 0, 20> bounded(app, {"sys0"});
  bounded = 5;
  bounded = 266;
  REQUIRE(bounded.snapshot() == 5);
  slider.value = -1;
  REQUIRE(slider.value.snapshot() == 0);
  slider.value = 1000;
  REQUIRE(slider.value.snapshot() == 100);
  Button<8> plain(app, "b1", 4);
  Button<8, Crop> crop(app, "b2", 4);
  Canvas canvas(app, 4);
  Waveform waveform(app, "w", 4, 2);
  FileBrowser<> browser(app, "fb", 4);
  TextSelect<> select(app, "sel", 4);
  Numeric<> digits(app, "n", 4);
  Audio<> audio(app, "a", 4);
  TextData<0> direct(app, {"tmp", "txt", 4});
  constexpr unsigned limit = TxFrame::MAX_PAYLOAD;
  ext::Wire w;
  REQUIRE(w.add(std::string(limit, 'a')).valid);
  REQUIRE(!w.add("b").valid);
  REQUIRE(!ext::Wire{}.add(std::string(limit+1, 'b')).valid);
  ext::Wire exact, overflow;
  exact.add(std::string(limit-9, 'x')).separator().add("get dp");
  REQUIRE(exact.valid && exact.used == limit);
  REQUIRE(exact.view().substr(limit-9) == "\xff\xff\xffget dp");
  overflow.add(std::string(limit-8, 'x')).separator().add("get dp");
  REQUIRE(!overflow.valid);
  REQUIRE(ext::Wire{}.quoted("\xd0\x90").view() == "\"\xd0\x90\"");
  REQUIRE(ext::Wire{}.quoted("\xc0").view() == "\"\xc0\"");
  REQUIRE(!ext::Wire{}.quoted(View("a\0b",3)).valid);
  REQUIRE(!ext::Wire{}.quoted("\xff").valid);
  REQUIRE(!ext::Wire{}.quoted(std::string(limit/2, '"')).valid);
  String<4> str;
  REQUIRE(str.assign("abc"_st) && !str.assign("abcd"));
  app.start();
  until([&] { return app.ready(); });
  REQUIRE(p.count("printh A2 31 30 30 30 30 30 30 30 FF FF FF") == 1);
  auto before = p.count("get dp");
  REQUIRE(app.currentPage() == 4 && p.count("get dp") == before);
  REQUIRE(app.readPageId().value == 4);
  REQUIRE(p.count("get dp") == before + 1);
  REQUIRE(app.readAckMode().value == 3);
  REQUIRE(plain.setPressedTextColor(Color{63488}) == Error::Ok);
  plain.setBackground(Color{31});
  crop.setBackground(Crop{9});
  suite::drawStatus(canvas, "wide");
  suite::drawStatus(canvas, "small", 176, 480);
  char source[] = "A\"B";
  REQUIRE(direct.write(source) == Error::Ok);
  source[0] = 'X';
  REQUIRE(app.command("add 2,0,7") == Error::Ok);
  until([&] { return p.count("get dp") == before + 2; });
  REQUIRE(p.count("tmp.txt=\"A\\\"B\"") == 1);
  REQUIRE(p.count("b1.pco2=63488") && p.count("b1.bco=31") &&
          p.count("b2.picc=9"));
  REQUIRE(p.count("xstr 0,440,800,40,0,65535,0,1,1,1,\"wide\""));
  REQUIRE(p.count("xstr 0,176,480,40,0,65535,0,1,1,1,\"small\""));
  REQUIRE(waveform.add(WaveChannel::Ch3, 255) == Error::Ok);
  REQUIRE(waveform.add(WaveChannel(4), 0) == Error::Invalid);
  REQUIRE(waveform.add(WaveChannel::Ch0, 256) == Error::Invalid);
  REQUIRE(waveform.clear() == Error::Ok);
  REQUIRE(app.readPageId().value == 4);
  REQUIRE(p.count("get dp") == before + 4);
  REQUIRE(p.count("add 2,3,255") && p.count("cle 2,255"));
  REQUIRE(browser.setSelectionColors(Color{7}, Color{9}) == Error::Ok);
  select.setSelectedTextColor(Color{42});
  select.setLineColor(Color{3});
  digits.setDigits(4);
  audio.setTimingMs(75);
  REQUIRE(app.get(audio.elapsed()).value == 75);
  REQUIRE(p.count("fb.bco2=7") && p.count("fb.pco2=9"));
  REQUIRE(p.count("sel.pco2=42") && p.count("sel.pco1=3"));
  REQUIRE(p.count("n.lenth=4") && p.count("a.tim=75"));
  p.inject({101, 4, 2, 1});
  until([&] { return ui.touched == 1; });
  b.setPosition({12, 34});
  b.setBackground(Image{7});
  auto x = b.x();
  REQUIRE(app.get(x).value == 12);
  REQUIRE(p.count("b0.pic=7"));
  b.setPosition({-21, -1});
  REQUIRE(app.get(x).value == -21);
  auto y = b.y();
  REQUIRE(app.get(y).value == -1);
  REQUIRE(app.post(Screen::open, &ui));
  until([&] {
    return p.count("message.txt=\"two\"") && ui.replaced == 1 &&
           message.text.status() == State::Confirmed;
  });
  REQUIRE(app.post([](void *p) { static_cast<Screen *>(p)->dialog->close(); },
                   &ui));
  until([&] {
    return ui.closed == 1 && p.count("message.txt=\"again\"") &&
           message.text.status() == State::Confirmed;
  });
  REQUIRE(app.currentPage() == 6);
  REQUIRE(app.post([](void *p) { static_cast<Screen *>(p)->dialog->close(); },
                   &ui));
  until([&] { return app.currentPage() == 4 && ui.closed == 2; });
  REQUIRE(app.post(Screen::open, &ui));
  until([&] { return app.currentPage() == 6 && ui.replaced == 2; });
  p.close();
  until([&] { return ui.lost == 1; });
  app.stop();
  REQUIRE(ui.lost == 1);
}
