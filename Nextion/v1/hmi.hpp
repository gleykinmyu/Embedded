#pragma once
#include "types.hpp"

namespace nex::v1 {
// Descriptions are immutable data from the editor, not live panel values.
enum class HmiKind : uint8_t {
  Waveform, Slider, Gmov, Video, Audio, TouchCap, Timer, NumericVar, StringVar,
  DualStateButton, Numeric, ScrollText, Checkbox, Radio, QRCode, XFloat,
  ExternalPicture, ComboBox, SlidingText, FileStream, FileBrowser, DataRecord,
  ToggleSwitch, TextSelect, Button, ProgressBar, Hotspot, Picture, CropPicture,
  Text, Gauge, Unknown
};
enum class HmiScope : int8_t { Unknown = -1, Local = 0, Global = 1 };
enum class HmiTouch : int8_t {
  Unknown = -1, Disabled = 0, Release = 1, Press = 2, Both = 3
};

template <HmiKind Kind, auto Page, auto Id, int MaxText, int Min, int Max>
struct HmiWidget {
  static constexpr HmiKind kind = Kind;
  static constexpr auto page = Page;
  static constexpr auto id = Id;
  static constexpr int textMax = MaxText, minimum = Min, maximum = Max;
  static constexpr size_t textBytes = MaxText < 0 ? 0 : size_t(MaxText) + 1;
  const char *name;
  int typeCode;
  HmiScope scope;
  HmiTouch send;
  // Missing numeric attributes have value -1.
  int x, y, width, height, font, sta, mode, format, direction;
  constexpr bool sendsPress() const {
    return send == HmiTouch::Press || send == HmiTouch::Both;
  }
  constexpr bool sendsRelease() const {
    return send == HmiTouch::Release || send == HmiTouch::Both;
  }
};

namespace hmi_detail {
// Convert only a matching descriptor. No descriptor is stored in a widget.
template <HmiKind Expected, size_t Capacity = 0, int Limit = -1>
struct HmiBinding {
  const char *name;
  PageId page;
  ComponentId id;
  template <HmiKind K, auto P, auto I, int T, int Low, int High,
            std::enable_if_t<
                Expected == K &&
                (!Capacity || T < 0 || Capacity > size_t(T)) &&
                (K != HmiKind::Slider ||
                 ((Low == -1 || Low == 0) && (High == -1 || High == Limit))), int> = 0>
  constexpr HmiBinding(const HmiWidget<K, P, I, T, Low, High> &w)
      : name(w.name), page(P), id(I) {}
};
} // namespace hmi_detail
} // namespace nex::v1
