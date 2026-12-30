# Optional Boot20 update indication

Include `<boot/indicator.hpp>`. A single LED can use the stage alone.
Call from the foreground loop with a monotonic millisecond counter.

```cpp
bool updateLed(boot::Stage stage, uint32_t ms) {
    return boot::Indicator{stage}.led(ms);
}
```

Use the return value as a logical GPIO level. Invert for active-low boards.
Idle is off. Copying, writing and restarting blink every 500 ms.
AwaitEject gives one short flash every 1200 ms. Checking, verifying and
confirming blink every 160 ms. Success stays on until cleared by the app.
Failure, interruption and rollback give three short flashes every 1600 ms.

For a display, optionally wrap the update backend before passing it to
the manager. Keep both objects alive for the lifetime of the manager.

```cpp
struct DisplaySink {
    boot::Indicator value{};
    void start(boot::ImageInfo) {}
    void operator()(boot::Indicator v) { value = v; }
};
DisplaySink output;
// backend implements boot::IFirmwareUpdate
boot::ObservedUpdate<DisplaySink> observed(backend, output);
```

Read `output.value.stage`, `.status` and `.percent()` from the same loop.
Use an activity animation for `boot::Indicator::unknown` (255).
For concurrent readers synchronize the snapshot in the application.
Callbacks execute synchronously. Keep them short and copy any needed
metadata in start(). Avoid rendering or waiting in the callbacks.

Progress measures accepted bytes in the wrapped backend's input stream.
Compressed transfers can count compressed bytes. A full bar means the
bytes were accepted. The application reports Success only after confirming
the new image. It also owns any pre-transfer stages, timeouts, persistent
markers and rollback detection. No GPIO, display, RTOS or storage driver
is required. See tests/indicator.cpp and tests/avr_link.cpp (TEST_INDICATOR).
