# Nextion changes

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
