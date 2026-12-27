# Run the examples on your computer

[Русская версия](README.ru.md)

Start in the repository root with CMake 3.20+ and a C++20 toolchain supporting
`std::barrier`. These programs use in-memory UART and SPI devices, model data and desktop
threads. They do not open a physical port or drive equipment.

```sh
cmake -S examples -B build/basic
cmake --build build/basic -j 2
ctest --test-dir build/basic --output-on-failure
```

Seven tests should pass. On Linux with Make or Ninja, run
`./build/basic/page_query` to see `sendme + FF FF FF`. For a multi-configuration
generator use `--config Release` when building and `-C Release` with CTest.

| Target | What to look for |
|---|---|
| [flash_read](flash_read.cpp) | Probe the W25Q16JV over a simulated SPI device and read `DATA` at address zero. The tick counter wraps during identification. |
| [deadlines](deadlines.cpp) | mem20 builds three delays. time20 fires them once at 10, 20 and 30 ms across a 32-bit tick rollover. |
| [clock_loop](../time20/examples/loop.cpp) | Convert a monotonically increasing counter to calendar seconds. |
| [loopback](../serial20/examples/console.cpp) | A six-byte message crosses a four-byte transmit buffer. Advance by the reported byte count. |
| [page_query](page_query.cpp) | Nextion::Nextion sends a page query through serial20. The simulator checks the command and all three terminators. |
| [movement](../motion20/examples/fixed_speed.cpp) | Allocate resources and a drive in the motion20 model and set a fixed-speed target. |
| [ui_queue](../task20/examples/ui.cpp) | A task20 notification wakes the consumer. The queue holds the individual replies. |

## Add jobs and configuration

These two examples require the Embedded Template Library. To use the same
headers as CI, run the following once from the root in a POSIX shell.

```sh
git clone https://github.com/ETLCPP/etl.git build/etl
git -C build/etl checkout --detach 081e920302e4062dbd122fc3c86255825ccaa666
cmake -S examples -B build/all -DEMBEDDED_ETL_INCLUDE="$PWD/build/etl/include"
cmake --build build/all -j 2
ctest --test-dir build/all --output-on-failure
```

Expect nine tests. If you already have ETL, skip the Git commands and set
`EMBEDDED_ETL_INCLUDE` to the directory containing `etl/delegate.h`.

* [jobs](../task20/examples/jobs.cpp) submits work from two owners and checks
  that callbacks run on the original threads. Keep owners alive until completion.
* [settings](settings.cpp) takes a snapshot, changes the source and checks that
  decoding the saved byte still produces 42. [save.hpp](../config20/examples/save.hpp)
  also shows how to connect ConfigManager to a storage job. The test only uses RAM.

To build one example use `cmake --build build/basic --target page_query`.
The examples have a separate CMake entry point and do not add executables to consumers.
