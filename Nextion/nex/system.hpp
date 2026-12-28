#pragma once
#include "model.hpp"
#include <timing/calendar.hpp>
namespace nex {
struct DateTime {
  int32_t year, month, day, hour, minute, second, weekday = 0;
  bool valid() const {
    return year >= 2000 && year <= 2099 && month >= 1 && month <= 12 &&
           day >= 1 && unsigned(day) <= timing::daysInMonth(uint16_t(year),timing::Month(month)) &&
           hour >= 0 && hour < 24 && minute >= 0 && minute < 60 &&
           second >= 0 && second < 60;
  }
};
enum class PinMode {
  PullUp = 0,
  Binding = 1,
  Output = 2,
  Pwm = 3,
  OpenDrain = 4
};
enum class Equalizer {
  Band0,
  Band1,
  Band2,
  Band3,
  Band4,
  Band5,
  Band6,
  Band7,
  Band8,
  Band9,
  Bass,
  Mid,
  Treble
};
template <class App> class SystemApi {
  App &app() { return static_cast<App &>(*this); }
  Result<int32_t> readVar(const char *name) {
    return app().get(Descriptor<int32_t>{{name}});
  }
  Error put(View name, int64_t n, int64_t max, int min = 0) {
    if (n < min || n > max)
      return Error::Invalid;
    return app().command(ext::Wire{}.add(name).add("=").number(n).view());
  }
  Error delayVar(View name, int64_t n) {
    return put(name, n, 65535, n == 0 ? 0 : 3);
  }
  static const char *eqName(Equalizer b) {
    constexpr const char *names[] = {
        nis::var::eq0, nis::var::eq1, nis::var::eq2, nis::var::eq3,
        nis::var::eq4, nis::var::eq5, nis::var::eq6, nis::var::eq7,
        nis::var::eq8, nis::var::eq9, nis::var::eql, nis::var::eqm,
        nis::var::eqh};
    return unsigned(b) < 13 ? names[unsigned(b)] : nullptr;
  }
  static const char *systemName(int i) {
    constexpr const char *names[] = {nis::var::sys0, nis::var::sys1,
                                     nis::var::sys2};
    return names[i];
  }
  static const char *audioName(int channel) {
    return channel ? nis::var::audio1 : nis::var::audio0;
  }
  static const char *rtc(unsigned i) {
    constexpr const char *names[] = {
        nis::var::rtc0, nis::var::rtc1, nis::var::rtc2, nis::var::rtc3,
        nis::var::rtc4, nis::var::rtc5, nis::var::rtc6};
    return names[i];
  }
  static const char *gpio(int i) {
    constexpr const char *names[] = {
        nis::var::pio0, nis::var::pio1, nis::var::pio2, nis::var::pio3,
        nis::var::pio4, nis::var::pio5, nis::var::pio6, nis::var::pio7};
    return names[i];
  }
  static const char *pwm(int i) {
    constexpr const char *names[] = {nis::var::pwm4, nis::var::pwm5,
                                     nis::var::pwm6, nis::var::pwm7};
    return names[i - 4];
  }

public:
  // Синхронные запросы из рабочей задачи. currentPage() читает локально.
  Result<int32_t> readPageId() { return readVar(nis::var::dp); }
  Result<int32_t> readAckMode() {
    auto mode = app().get(Descriptor<BkCmd>{{nis::var::bkcmd}});
    return {int32_t(mode.value), mode.error};
  }
  Error setBrightness(int64_t n) { return put(nis::var::dim, n, 100); }
  Error setBrightnessDefault(int64_t n) { return put(nis::var::dims, n, 100); }
  Result<int32_t> readBrightness() { return readVar(nis::var::dim); }
  Result<int32_t> readBrightnessDefault() { return readVar(nis::var::dims); }
  Result<int32_t> readSerialSleep() { return readVar(nis::var::ussp); }
  Result<int32_t> readTouchSleep() { return readVar(nis::var::thsp); }
  Result<int32_t> readWakePage() { return readVar(nis::var::wup); }
  Result<int32_t> readTouchWakeEnabled() { return readVar(nis::var::thup); }
  Result<int32_t> readSerialWakeEnabled() { return readVar(nis::var::usup); }
  Result<int32_t> readCoordinatesEnabled() { return readVar(nis::var::sendxy); }
  Result<int32_t> readSystemVariable(int i) {
    return unsigned(i) < 3 ? readVar(systemName(i)) : Result<int32_t>{};
  }
  Error setSystemVariable(int i, int64_t value) {
    return unsigned(i) < 3 ? put(systemName(i), value, INT32_MAX, INT32_MIN)
                           : Error::Invalid;
  }
  Error setSerialSleep(int64_t seconds) {
    return delayVar(nis::var::ussp, seconds);
  }
  Error setTouchSleep(int64_t seconds) {
    return delayVar(nis::var::thsp, seconds);
  }
  Error setTouchWakeEnabled(bool on) { return put(nis::var::thup, on, 1); }
  Error setSerialWakeEnabled(bool on) { return put(nis::var::usup, on, 1); }
  template <class E, std::enable_if_t<acceptsId<E, PageTag>, int> = 0>
  Error setWakePage(E page) {
    return setWakePage(int64_t(page));
  }
  static constexpr unsigned WakeCurrentPage = 255;
  Error setWakePage(int64_t page) {
    return put(nis::var::wup, page, WakeCurrentPage);
  }
  Error setCoordinatesEnabled(bool on) { return put(nis::var::sendxy, on, 1); }
  static constexpr unsigned AllComponents = 255;
  Error setTouchEnabled(bool on) {
    return app().command(ext::Wire{}
                             .instruction(nis::verb::tsw)
                             .number(AllComponents)
                             .add(",")
                             .number(on)
                             .view());
  }
  Error calibrateTouch() { return app().command(nis::verb::cali); }
  Result<int32_t> readTouchValue(int i) {
    constexpr const char *names[] = {nis::var::tch0, nis::var::tch1,
                                     nis::var::tch2, nis::var::tch3};
    return unsigned(i) < 4 ? readVar(names[i]) : Result<int32_t>{};
  }
  Error setRtc(DateTime t) {
    if (!t.valid())
      return Error::Invalid;
    // Avoid a transient February 31 when changing month/year.
    auto e = put(rtc(2), 1, 31);
    int32_t v[] = {t.year, t.month, t.day, t.hour, t.minute, t.second};
    for (unsigned i = 0; i < 6 && e == Error::Ok; ++i)
      e = put(rtc(i), v[i], 2099);
    return e;
  }
  Result<DateTime> readRtc() {
    for (int retry = 0; retry < 3; ++retry) {
      int32_t v[8];
      for (int i = 0; i < 8; ++i) {
        auto r = readVar(rtc(i ? i - 1 : 5));
        if (!r)
          return {{}, r.error};
        v[i] = r.value;
      }
      if (v[0] != v[6])
        continue;
      DateTime t{v[1], v[2], v[3], v[4], v[5], v[6], v[7]};
      return {t, t.valid() && t.weekday >= 0 && t.weekday <= 6 ? Error::Ok
                                                               : Error::Panel};
    }
    return {{}, Error::Busy};
  }
  Error configurePin(int pin, PinMode mode, View component = {},
                     PageId page = Global) {
    if (unsigned(pin) > 7 || unsigned(mode) > 4 ||
        (mode == PinMode::Pwm && (pin < 4 || pin < App::firstPwmPin)))
      return Error::Invalid;
    if (mode == PinMode::Binding) {
      if (component.empty() || page == Global ||
          component.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN"
                                      "OPQRSTUVWXYZ0123456789_") != View::npos)
        return Error::Invalid;
    } else if (!component.empty())
      return Error::Invalid;
    return app().command(ext::Wire{}
                             .instruction(nis::verb::cfgpio)
                             .number(pin)
                             .add(",")
                             .number(int(mode))
                             .add(",")
                             .add(component.empty() ? "0" : component)
                             .view(),
                         page);
  }
  Error writePin(int pin, bool on) {
    return unsigned(pin) < 8 ? put(gpio(pin), on, 1) : Error::Invalid;
  }
  Result<int32_t> readPin(int pin) {
    return unsigned(pin) < 8 ? readVar(gpio(pin)) : Result<int32_t>{};
  }
  Error setPwm(int pin, int64_t duty) {
    return pin >= 4 && pin >= App::firstPwmPin && pin <= 7
               ? put(pwm(pin), duty, 100)
               : Error::Invalid;
  }
  Result<int32_t> readPwm(int pin) {
    return pin >= 4 && pin >= App::firstPwmPin && pin <= 7 ? readVar(pwm(pin))
                                                           : Result<int32_t>{};
  }
  Error setPwmFrequency(int64_t hz) {
    return put(nis::var::pwmf, hz, 65535, 1);
  }
  Result<int32_t> readPwmFrequency() { return readVar(nis::var::pwmf); }
  Error setVolume(int64_t n) { return put(nis::var::volume, n, 100); }
  Result<int32_t> readVolume() { return readVar(nis::var::volume); }
  Error setEqualizer(Equalizer band, int64_t level) {
    auto name = eqName(band);
    return name ? put(name, level, 15) : Error::Invalid;
  }
  Result<int32_t> readEqualizer(Equalizer band) {
    auto name = eqName(band);
    return name ? readVar(name) : Result<int32_t>{};
  }
  Error play(AudioChannel c, int64_t id, bool loop = false) {
    return play(int(c), id, loop);
  }
  Error setPlayback(AudioChannel c, Playback state) {
    return setPlayback(int(c), state);
  }
  Result<Playback> readAudioState(AudioChannel c) {
    if (unsigned(c) > 1)
      return {};
    return app().get(Descriptor<Playback>{{audioName(int(c))}});
  }
  Error play(int channel, int64_t id, bool loop = false) {
    if (unsigned(channel) > 1 || id < 0 || id > UINT32_MAX)
      return Error::Invalid;
    return app().command(ext::Wire{}
                             .instruction(nis::verb::play)
                             .number(channel)
                             .add(",")
                             .number(id)
                             .add(",")
                             .number(loop)
                             .view());
  }
  Error setPlayback(int channel, Playback state) {
    return unsigned(channel) < 2 ? put(audioName(channel), int(state), 2)
                                 : Error::Invalid;
  }
  Result<int32_t> readAudioState(int channel) {
    return unsigned(channel) < 2 ? readVar(audioName(channel))
                                 : Result<int32_t>{};
  }
};
} // namespace nex
