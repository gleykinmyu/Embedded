# Nextion changes

## 1.1.0-dev (unreleased)

- Group independent physical IDs with touchGroup. Generated descriptors must be unique and on one page.
- Optional MCU gestures use onEvent and preserve physical touch frames. Choose gestures or extendedTouch per display.
- Add shortPressed, longReleased and cancelled to components and groups. Existing longPressed also accepts MCU gestures.
- Add cancelGesture for UI remapping and a host example. No change to Event storage or worker count.
- Correct the stale CMake prerelease suffix.

## 1.0.0 (2026-12-29)

- First stable C++20 release. Nextion runtime and public API are unchanged
  from RC7. Pin the whole Embedded tag `nextion-v1.0.0` for compatible
  mem20, io20, time20, serial20 and misc20 versions.
- For ordinary Nextion panels keep extendedTouch disabled. The optional
  HMI LongPress protocol is documented in the [guide](README.md#длительное-нажатие).
- Page-scoped commands can return PageChanged after navigation. The cancelled
  counter records this separately from timeouts and communication errors.
- Release accepted with an explicit exception. RC7 ran for 22 h 27 min 46 s
  before one cancellation stopped the strict 24 h test (FAIL). QEMU reproduced
  the signature by navigating home during stress. The physical trigger
  remains unconfirmed. See the [lab record](https://github.com/gleykinmyu/Embedded-Archive/tree/main/labs/Nextion/results/1.0.0).

## 1.0.0-rc7

- Opt into HMI-generated LongPress with Config::extendedTouch. Strict framing
  remains the default. Only component frames (0x65) may carry state 2.
- Add TouchState::LongPress, Event::isLongPress() and component.longPressed(e).
  Review exhaustive switches and replace !isPress() with isRelease() where needed.
- Reject non-binary click arguments. Coordinate events still require 0 or 1.
- Suite43 page 05 demonstrates a single long action at 800 ms. Timing and
  suppression of the subsequent Release belong to the HMI.

## 1.0.0-rc6

- Preserve signed SlidingText offsets and prevent unsigned wrap in SlidingLog.
- Keep valid bytes received with latched UART errors during reconnect.
- Recover a startup preamble after one unknown header in backoff. Measure
  sync and link latency from the preamble or a standalone READY frame.

- Require tagged ID enums and checked integer conversions. Use typed scroll, wave and file options.
- Move extension helpers to nex::ext and isolate RC4 session code in tests.
- Bound transfer buffers with spans and handle cancellation during setup.
- Document TX sizing and time20 migration in [the migration guide](docs/API-NEXT.ru.md).

## 1.0.0-rc5 · software candidate

Added a SlidingText log example with bounded mem20 storage and touch-controlled scrolling.

Breaking change from RC4. Include `nex.hpp` and link `Nextion::Nextion`.
The application namespace is `nex`. Regenerate typed HMI headers.
Use `get()` for a checked result and `serviceOnPage()` for exclusive operations.
The binary engine owns one transaction and no secondary application.
See [migration notes](docs/RC5.ru.md). Hardware acceptance is pending.

## 1.0.0-rc4 · prepared for acceptance

Compared with Embedded 371599e:

- Reject conversions from temporary v1::String values to borrowed View.
  Store the snapshot in a local variable before borrowing its view.
- Support assigning an overlapping substring to the same String.
- Return current uptime and queue peaks in protocolSnapshot().
- Exercise controls, text, navigation, brightness and waveform samples
  in host examples. Compile the TFT integration example without starting it.
- Parse multiple commands per write in the host panel fixture.

[API review and resource measurements](docs/RC4.ru.md).
This candidate still needs hardware acceptance. No stable release is implied.
