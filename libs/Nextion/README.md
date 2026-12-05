# Nextion

C++17-библиотека для Nextion по UART: очередь команд, Session, компоненты HMI.

## Быстрый старт

```cpp
#include "nexEvent.hpp"

class MyApp : public nex::Application {
public:
    MyApp(BIF::IByteStream& uart, ClockMsFn ms)
        : Application(uart, {800, 480}, {ms})
    {}
};

void loop() {
    app.update();  // pump: TX/RX, timeout, dispatch
}
```

Рекомендуемый **`bkcmd`**: `OnFailure` в prod (ошибки attr без шума Success); `Always` — только для отладки (example4/6).

## Профили и миграция

| Заголовок | Приложение | CMake |
|---|---|---|
| `nexEvent.hpp` | `Application` или `AppUI<N>`, события и команды | `Nextion::Event` |
| `nexFull.hpp`, `nex.hpp` | `FullApplication` или `FullUI<N>`, дополнительно запросы | `Nextion::Full` |
| `nexService.hpp` | `ServiceApp<Base>`, transparent/raw и TFT Upload | `Nextion::Service` |
| `linux/nexPosixSerial.hpp` | `linuxio::Serial`, монотонные часы и ограниченное idle-ожидание | `Nextion::Linux` |

Замените прежний `attr.get()` на `app.get(attr)` и используйте Full в
коде, которому нужны запросы. Передавайте типизированное Full-приложение
из владельца страницы. `IPage::app` по-прежнему имеет тип `Application&`.
`get` возвращает принятие в FIFO. Ответ поступает в `onResponse`, итог
операции в `onCompletion`.

FIFO сохраняет порядок `set → get → set`. После неоднозначного завершения
запроса остаётся блокировка чтений до `resumeReadsAfterSync()`. Перед
вызовом синхронизируйте панель и транспорт. `clearErrors()` очищает
диагностику и не подтверждает синхронизацию.

Числовые и строковые зеркала показывают `mirrorState()`. `Pending` означает
принятие записи, `Sent` — передачу в UART, `Confirmed` — входящее значение
или подтверждённую запись. `applyValue` обновляет зеркало без отправки команды.
У `String<N>` прежняя ёмкость N вместе с NUL. При повторной записи библиотека
ждёт освобождения предыдущего буфера. Переданный извне буфер `String<0>`,
включая срез для append, остаётся неизменным до завершения. Не меняйте напрямую
`String<N>::buf`, пока запись использует его. Компоненты и их атрибуты должны
оставаться живыми до обработки завершений и ответов. Если после запроса поставлена
более свежая запись в то же зеркало, ответ запроса пропускается, а completion
сохраняется.

`SlidingLog::tick()` отправляет накопленный текст. `tick(fullApp)` также
запрашивает положение прокрутки после отпускания. Для раздельного
Event-приложения состояние прокрутки можно передавать через HMI user events.

Опциональные виджеты DataRecord, FileBrowser и Media подключаются через
`comp/nexExComponents.hpp`.

Examples: `examples/exampleN/` (заголовки), полный проект — `examples/stm/` (`pio run -e exampleN`).

| env | Смысл |
|-----|--------|
| example1 | Страницы, MsgBox |
| example2 | Две страницы по 10 кнопок с фиксированными ID (default) |
| example3 | Compiled id 1…10 |
| example4 | Автотест ошибок |
| example5 | Все базовые виджеты + demo_controls |
| example6 | Latency bench (HMI как example5) |

## Сборка библиотеки (`library.json`)

Исходники подключаются через `srcFilter`:

```json
"srcFilter": "+<app/*.cpp> +<comp/*.cpp> +<core/*.cpp> +<full/*.cpp> +<service/*.cpp> +<overlay/*.cpp> +<overlay/comp/*.cpp>"
```

**При добавлении нового `.cpp`:** положите файл в одну из этих пап верхнего уровня (`app/`, `comp/`, `core/`, `full/`, `service/`, `overlay/`) — маска `*/*.cpp` его подхватит. Если нужна **новая папка** или вложенный путь (`app/foo/bar.cpp`) — обновите `library.json`, иначе линковка даст undefined symbol.

## Нативная сборка

```sh
cmake -S libs/Nextion -B /tmp/nextion-native
cmake --build /tmp/nextion-native
ctest --test-dir /tmp/nextion-native -V
```

Команды выполняются из корня Embedded. Для Event-only добавьте
`-DNEXTION_BUILD_FULL=OFF -DNEXTION_BUILD_SERVICE=OFF`. Для генерации
метаданных укажите `-DNEXTION_HMI_INPUT=/path/to/panel.HMI` при конфигурации
и соберите цель `nextion_hmi`. PlatformIO сохраняет свой HMI Sync.

Linux-адаптер открывает tty в raw 8N1. Чтение и запись неблокирующие.
`availableForWrite()` возвращает 1 при готовности и 0 при ожидании.
`drain(ms)` ограниченно ждёт опустошения очереди Linux tty, `flush()`
использует 20 мс. Проверить детализацию можно через `lastError()`. Hangup
закрывает файловый дескриптор. Для периодического обслуживания используйте
`steadyClockMs` и `idleOneMillisecond`, либо `waitReadable(ms)` с конечным
таймаутом между вызовами `update()`.

[Формат пользовательских кадров и пример HMI](USER_EVENTS.md).

## Конфигурация

Размер очереди Session задаётся глобальным compile-time define в `nexConfig.hpp`:

```cpp
#ifndef NEX_SESSION_QUEUE_CAPACITY
#define NEX_SESSION_QUEUE_CAPACITY 64u
#endif
```

Для проекта на PlatformIO можно переопределить его через `build_flags`:

```ini
build_flags =
    -DNEX_SESSION_QUEUE_CAPACITY=16
```

`NEX_SESSION_QUEUE_CAPACITY` должен быть больше `0`. Размер слота вычисляется из размеров и выравнивания встроенных команд.

## Комментарии в коде (NEX-R405)

Публичный API в `app/`, `core/`, база `comp/`: **RU** для смысла и протокола; идентификаторы — как в коде в `` `бэктиках` `` (`Application::onStatus`, `0x65`, NIS §…). `.cpp` — только неочевидная логика; массовые листья `nexComponents.hpp` — без per-attr правок.

## Backlog / docs

| Файл | Содержание |
|------|------------|
| [README.md](README.md) | Этот файл — quick start, examples |
| [REFACTORING.md](REFACTORING.md) | Полная история рефакторинга |
| [REFACTORING_REWORKED.md](REFACTORING_REWORKED.md) | Активный backlog (уточнённый scope) |
| [REFACTORING_DEFERRED.md](REFACTORING_DEFERRED.md) | Отложено |
| [TRANSPARENT_PROTOCOL.md](TRANSPARENT_PROTOCOL.md) | Буферы, восстановление, TFT Upload и стендовые проверки |
| [smartApp/IdMap.md](smartApp/IdMap.md) | Архив Discover / Flash |
