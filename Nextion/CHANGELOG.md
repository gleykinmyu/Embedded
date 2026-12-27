# Nextion changes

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
