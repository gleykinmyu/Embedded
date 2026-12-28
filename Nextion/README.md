# Nextion after 1.0.0-rc5 with Embedded C++20

[Changes since RC5 and RAM sizing](docs/API-NEXT.ru.md)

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
