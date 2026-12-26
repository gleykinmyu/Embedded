# Embedded

C++20 libraries for embedded applications.

Add the required include directories to your build. For a first integration use
`mem20/include`, `time20/include`, `io20/include`, `job20/include`,
`task20/include` and `config20/include`. Select the sources in `io20/src`
and adapters in `io20/adapters` for your platform.

Provide ETL for headers using `etl/delegate.h`. FreeRTOS and FatFs headers
are required for the corresponding integrations. These dependencies are
distributed separately.

No license for reuse has been granted in this repository yet.
