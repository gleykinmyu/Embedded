# Nextion 1.1.0-dev with Embedded C++20

[Группы касаний и жесты на MCU](docs/GESTURES.ru.md) · [Пример](examples/quickstart/gestures.cpp)

For the previous stable release use tag `nextion-v1.0.0` for the library and its C++20 dependencies.
[Release notes](CHANGELOG.md) · [Suite43 acceptance record](https://github.com/gleykinmyu/Embedded-Archive/tree/main/labs/Nextion/results/1.0.0)

[LongPress](#длительное-нажатие) · [RC6 migration and RAM sizing](docs/API-NEXT.ru.md)

[RC5 migration and measurements](docs/RC5.ru.md)

[Руководство на русском](docs/GUIDE.ru.md) · [Компоненты](docs/COMPONENTS.ru.md) · [Примеры](examples/quickstart/) · [Аудит и память RC4](docs/RC4.ru.md) · [Changes](CHANGELOG.md)

Start with [page_query](../examples/page_query.cpp). It sends a page query through
a simulated UART and verifies the bytes on the wire. From the repository root:

```sh
cmake -S examples -B build/examples
cmake --build build/examples --target page_query
ctest --test-dir build/examples -R '^page_query$' --output-on-failure
```

## Link an application

Add Embedded once, after creating the application target. Adjust the path to
your checkout.

```cmake
add_subdirectory(Embedded embedded-build EXCLUDE_FROM_ALL)
target_link_libraries(controller PRIVATE Nextion::Nextion)
```

| Target | Use |
| --- | --- |
| Nextion::Nextion | Application, typed reads, components and optional exclusive transfers |
| Nextion::Generated | Typed HMI header and Nextion::Nextion |

Include `nex.hpp`. Use `nex::Application<>` by default. Select
`nex::Application<nex::ServiceConfig>` and allocate one `nex::Transfer` per
concurrent caller for binary transfers. Do not link the RC4 test fixture.

Embedded supplies misc20, mem20, io20, time20 and serial20 through the public
CMake dependencies. Standalone builds use sibling include directories when
targets are absent. Keep all five directories beside Nextion. For manual
builds add their include directories and the Nextion directory. The STM32F4
UART adapter also needs serial20/adapters and the board's CMSIS headers.

Use io::Status and the status and value fields of io::Result<T> when adapting
older code. Set TIME20_TIMESTAMP64 consistently across the application.
It changes timing::Timestamp. The millisecond deadline remains
a four-byte timing::Timeout in both configurations.

## Bind a display

Set NEXTION_HMI_INPUT to the absolute path of your HMI before adding Embedded.
The default generator format is v1 (typed descriptors in namespace nex). For strict validation set NEXTION_HMI_CONTRACT
to the matching JSON contract. Link Nextion::Generated and include
`nexHmiConfig.hpp`. Generation requires Python 3. The legacy header format
is an option for existing HMI projects, independent of the C++20 requirement.

## Test the library

```sh
cmake -S Nextion -B build/nextion
cmake --build build/nextion -j 4
ctest --test-dir build/nextion --output-on-failure
```

Host tests need no physical display. The Suite43
HMI and QEMU firmware are external test fixtures. On the netduinoplus2 model
use a simulation build with a 168 MHz SysTick input even if RCC reports HSI.
Keep the hardware clock configuration separate.

[Пример SlidingLog на основе SlidingText и mem20](examples/sliding_log/)

### Длительное нажатие

Для HMI с расширением события компонента включите настройку в конфигурации приложения.

```cpp
struct PanelConfig : nex::Config {
  static constexpr bool extendedTouch = true;
};
```

Для распознавания на микроконтроллере см. [gestures и touchGroup](docs/GESTURES.ru.md).
Ниже описан режим, в котором длительность определяет панель.

По умолчанию парсер принимает только Release (0) и Press (1). В расширенном
режиме для 0x65 разрешён также LongPress (2). Координаты 0x67/0x68 и команда
`click` по-прежнему принимают только 0/1. Поддержка требуется с обеих сторон.
Обычный HMI самостоятельно LongPress не формирует.

В Suite43 на странице 05 Touch Capture запускает таймер на 800 мс.
Отключите автоматическую отправку ID для обоих событий управляемой кнопки.
При коротком касании HMI отправляет Press → Release, при удержании Press →
LongPress ровно один раз. После LongPress отпускание не вызывает Release.
Порог задаёт HMI. На смене страницы отменяйте таймер. На потере связи
сбрасывайте локальное состояние подсветки и незавершённых действий.

```cpp
void onEvent(const nex::Event& e) override {
  if (button.pressed(e))     highlight();
  if (button.released(e))    selectGroup();
  if (button.longPressed(e)) openSettings();
}
```

В обработчике с готовой маршрутизацией доступны `e.isPress()`, `e.isRelease()`
и `e.isLongPress()`. Смысл Release как короткого действия зависит от HMI.
Не считайте любое событие, отличное от Press, отпусканием.

TODO: при появлении задачи автоповтора согласовать отдельный LongRelease
и отмену жеста. Сейчас физический момент отпускания после LongPress по 0x65 неизвестен.
