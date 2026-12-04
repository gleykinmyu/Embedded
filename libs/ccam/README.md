# ccam

Библиотека **Convertible Protocol v3.05** (Panasonic camera + pan/tilt).

Транспорт — `BIF::IByteStream` (UART / RS-422 / RS-485). DE/RE для half-duplex
делайте внутри реализации потока (`write` / `flush`).

## Подключение

Нужен каталог `libs/Interfaces` (`ibyte_stream.hpp`).

```cpp
#include "ccam.hpp"
#include "devices/devices.hpp"
#include "ibyte_stream.hpp"

uint32_t nowMs(); // монотонные ms

class MyUart : public BIF::IByteStream { /* ... */ };

MyUart uart;
uart.open(ccam::kBaudRate);

ccam::Rs485Transport bus(uart, &nowMs);
ccam::devices::He130Camera camera(bus);
ccam::devices::He130Pt pt(bus);
```

PlatformIO: `lib/ccam` + `lib_extra_dirs` на `Interfaces`.

## Совместное использование шины

Передайте общий `BIF::ILockable` в `Transport`, если к шине обращаются
несколько задач. Блокировка удерживается на весь обмен камеры, включая
ожидание ACK и кадра ответа. Если используется стандартный `nullLockable()`,
обмены должен сериализовать вызывающий код. В ESP_CAM это делает `DeviceLock`.
Прямой доступ к потоку через `stream()` также требует внешней сериализации.

## Структура каталогов

```
lib/ccam/
├── library.json
├── README.md
├── include/
│   ├── ccam.hpp
│   ├── transport/     # Rs485Transport поверх IByteStream
│   ├── protocol/
│   ├── catalog/
│   └── devices/
├── src/
└── examples/
```

## Примеры

[examples/README.md](examples/README.md) — `ptz_panel`.
