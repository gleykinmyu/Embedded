#include "panel.hpp"
#include "v1/components.hpp"
#include "v1/discovery.hpp"
#include "v1/files.hpp"
using namespace nex::v1;
struct Device : Panel {
  uint32_t baud = 0;
  bool rollover = true;
  bool open(uint32_t rate) override {
    baud = rate;
    return true;
  }
  size_t write(const uint8_t *b, size_t n) override {
    return Panel::write(b, baud == 250000 ? n : std::min(n, size_t(3)));
  }
  void execute(std::string s) override {
    if (s.size() >= 7 && s.substr(s.size() - 7) == "connect") {
      REQUIRE(s == std::string(3, char(255)) + "connect" || s == "connect");
      if (baud != 115200)
        return;
      push({0x88});
      std::string reply =
          "comok 1,38024-0,NX4827P043_011C,99,61488,SERIAL,16777216-921600";
      rx.insert(rx.end(), reply.begin(), reply.end());
      push({});
      return;
    }
    if (s == "get rtc5" && rollover) {
      log.push_back(s);
      rollover = false;
      numeric(59);
      return;
    }
    if (s == "findfile \"ram/a\",sys2")
      vars["sys2"] = "1";
    if (s == "finddir \"sd0/demo/\",sys2")
      vars["sys2"] = "0";
    Panel::execute(s);
  }
};
struct Profile : ServiceConfig {
  static constexpr unsigned heartbeatMs = 65;
};
struct Intelligent : Profile {
  static constexpr int firstPwmPin = 6;
};
struct Sink : Ui {
  std::atomic<int> transitions{0};
  void onSleepChanged(bool) override { ++transitions; }
};
int main() {
  Device p;
  const uint32_t rates[] = {9600, 115200};
  auto info = discover(p, 250000, rates, 80);
  REQUIRE(info && info.value.baud == 115200 &&
          info.value.model.view() == "NX4827P043_011C" &&
          info.value.series() == 'P' && info.value.flashBytes == 16777216);
  REQUIRE(panelInfo(p, 115200, 80));
  REQUIRE(!parsePanelInfo("comok 1,123-0,NX,1,1,S,4294967296", 9600));
  REQUIRE(!parsePanelInfo("comok 1,123-a,NX,1,1,S,45", 9600));
  REQUIRE(parsePanelInfo("comok 1,123-256,NX,1,1,S,45", 9600).value.address ==
          256);
  const uint32_t missing[] = {57600};
  REQUIRE(discover(p, 250000, missing, 40).error == Error::Timeout &&
          p.baud == 250000);
  Sink ui;
  {
    Application<Intelligent> panel(p, ui, Panel::idle);
    REQUIRE(panel.setPwm(4, 50) == Error::Invalid);
    REQUIRE(panel.configurePin(5, PinMode::Pwm) == Error::Invalid);
    REQUIRE(panel.readPwm(4).error == Error::Invalid);
  }
  Application<Profile> app(p, ui, Panel::idle);
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  REQUIRE(app.setBrightness(-1) == Error::Invalid &&
          app.setBrightness(256) == Error::Invalid &&
          app.setBrightnessDefault(101) == Error::Invalid);
  REQUIRE(app.setBrightness(0) == Error::Ok && app.readBrightness().value == 0);
  REQUIRE(app.setBrightnessDefault(100) == Error::Ok &&
          app.readBrightnessDefault().value == 100);
  REQUIRE(app.setSerialSleep(2) == Error::Invalid &&
          app.setTouchSleep(65536) == Error::Invalid);
  REQUIRE(app.setSerialSleep(0) == Error::Ok &&
          app.setTouchSleep(3) == Error::Ok);
  REQUIRE(app.setTouchWakeEnabled(true) == Error::Ok &&
          app.setSerialWakeEnabled(false) == Error::Ok &&
          app.setWakePage(255) == Error::Ok);
  REQUIRE(app.setTouchEnabled(true) == Error::Ok &&
          app.setCoordinatesEnabled(true) == Error::Ok && app.readTouchValue(0));
  REQUIRE(app.readTouchSleep().value == 3 && app.readSerialSleep() &&
          app.readWakePage().value == 255);
  REQUIRE(app.readTouchWakeEnabled().value == 1 && app.readSerialWakeEnabled() &&
          app.readCoordinatesEnabled().value == 1);
  REQUIRE(app.setSystemVariable(1, -42) == Error::Ok &&
          app.readSystemVariable(1).value == -42);
  REQUIRE(app.setSystemVariable(3, 0) == Error::Invalid);
  REQUIRE(app.setRtc({2025, 2, 29, 0, 0, 0}) == Error::Invalid);
  REQUIRE(app.setRtc({2024, 2, 29, 12, 0, 7}) == Error::Ok);
  auto date = app.readRtc();
  REQUIRE(date && date.value.day == 29 && date.value.second == 7 &&
          p.count("get rtc5") == 4 && !p.count("rtc6=0"));
  REQUIRE(app.configurePin(3, PinMode::Pwm) == Error::Invalid);
  REQUIRE(app.configurePin(0, PinMode::Binding, "b0", 4) == Error::Ok);
  REQUIRE(app.configurePin(2, PinMode::Output) == Error::Ok &&
          app.writePin(2, true) == Error::Ok && app.readPin(2).value == 1);
  REQUIRE(app.setPwmFrequency(0) == Error::Invalid &&
          app.setPwm(4, 101) == Error::Invalid);
  REQUIRE(app.setPwmFrequency(1000) == Error::Ok &&
          app.readPwmFrequency().value == 1000);
  REQUIRE(app.setPwm(4, 50) == Error::Ok &&
          app.configurePin(4, PinMode::Pwm) == Error::Ok &&
          app.readPwm(4).value == 50);
  REQUIRE(app.play(2, 0) == Error::Invalid &&
          app.setEqualizer(Equalizer::Mid, 16) == Error::Invalid);
  REQUIRE(app.setVolume(60) == Error::Ok && app.readVolume().value == 60);
  REQUIRE(app.setEqualizer(Equalizer::Bass, 7) == Error::Ok &&
          app.readEqualizer(Equalizer::Bass).value == 7);
  REQUIRE(app.setEqualizer(Equalizer::Band9, 12) == Error::Ok &&
          app.readEqualizer(Equalizer::Band9).value == 12);
  REQUIRE(app.play(AudioChannel::Second, 5, true) == Error::Ok);
  for (auto state : {Playback::Pause, Playback::Resume, Playback::Stop}) {
    REQUIRE(app.setPlayback(AudioChannel::Second, state) == Error::Ok &&
            app.readAudioState(AudioChannel::Second).value == state &&
            app.readAudioState(1).value == int(state));
  }
  Video clip(app, "clip", 4);
  REQUIRE(clip.seek(500) == Error::Ok && app.get(clip.elapsed()).value == 500);
  REQUIRE(app.get(clip.duration()) && p.count("get clip.stim") == 1);
  REQUIRE(clip.setPlayback(Playback::Pause) == Error::Ok);
  REQUIRE(app.get(clip.playbackState()).value == Playback::Pause);
  REQUIRE(app.command("clip.from=1") == Error::Ok);
  REQUIRE(app.get(clip.sourceType()).value == MediaSource::File);
  REQUIRE(clip.seek(UINT32_MAX) == Error::Invalid);
  Canvas c(app, 4);
  REQUIRE(c.clear({1}) == Error::Ok && c.picture({-1, 2}, {3}) == Error::Ok &&
          c.crop({1, 2}, 3, 4, {5}) == Error::Ok);
  REQUIRE(c.copy({1, 2}, 3, 4, {5, 6}, {7}) == Error::Ok);
  REQUIRE(c.rectangle({3, 2}, {-4, 6}, {42}) == Error::Ok &&
          c.circle({3, 2}, 4, {1}, true) == Error::Ok);
  REQUIRE(c.bordered({1, 1}, 10, 10, {3}, {4}) == Error::Ok);
  REQUIRE(c.text({1, 2}, 30, 20, "a\"b") == Error::Ok);
  REQUIRE(c.characterSpacing(1) == Error::Ok && c.lineSpacing(2) == Error::Ok &&
          c.touchColor({3}) == Error::Ok && c.drawOnTouch(true) == Error::Ok);
  Files fs(app, 4);
  REQUIRE(fs.remove("sd0/../a") == Error::Invalid &&
          fs.removeDir("sd0/") == Error::Invalid &&
          fs.remove("ram/*") == Error::Invalid);
  REQUIRE(fs.create("ram/a", 5) == Error::Ok);
  auto file = fs.exists("ram/a"), dir = fs.dirExists("sd0/demo");
  REQUIRE(file && file.value && dir && !dir.value && !fs.exists("ram/unknown"));
  REQUIRE(fs.rename("ram/a", "ram/b") == Error::Ok &&
          fs.remove("ram/b") == Error::Ok);
  REQUIRE(fs.createDir("sd0/demo") == Error::Ok &&
          fs.renameDir("sd0/demo", "sd0/b") == Error::Ok &&
          fs.removeDir("sd0/b") == Error::Ok);
  REQUIRE(app.readBrightness());
  for (auto s : {"cfgpio 0,1,b0", "cfgpio 4,3,0", "play 1,5,1", "cls 1",
                 "pic -1,2,3", "picq 1,2,3,4,5", "xpic 1,2,3,4,5,6,7",
                 "draw -4,2,3,6,42", "cirs 3,2,4,1", "fill 2,2,8,8,3",
                 "xstr 1,2,30,20,0,65535,0,1,1,3,\"a\\\"b\"",
                 "newfile \"ram/a\",5", "refile \"ram/a\",\"ram/b\"",
                 "redir \"sd0/demo/\",\"sd0/b/\"", "deldir \"sd0/b/\""})
    REQUIRE(p.count(s) == 1);
  REQUIRE(app.sleep() == Error::Ok);
  until([&] { return app.sleeping() && ui.transitions == 1; });
  auto before = p.count("sendme");
  std::this_thread::sleep_for(std::chrono::milliseconds(210));
  REQUIRE(before == p.count("sendme") &&
          app.readBrightness().error == Error::Disconnected);
  p.page = 5;
  REQUIRE(app.wake() == Error::Ok);
  until([&] { return app.pagePrepared(5) && ui.transitions == 2; });
  p.inject({0x86});
  until([&] { return app.sleeping() && ui.transitions == 3; });
  p.inject({0x87});
  until([&] { return app.pagePrepared(5) && ui.transitions == 4; });
  p.inject({0x86});
  until([&] { return app.sleeping(); });
  p.inject({0, 0, 0});
  until([&] { return app.pagePrepared(5); });
  REQUIRE(!app.statistics().timeouts && p.count("sleep=0") == 1);
  app.stop();
}
