#include "app.hpp"
demo::Terminal terminal(demo::pums);
demo::View snapshot{};
svc::Work service(io::IByteStream& port) noexcept {
    return terminal.poll(port, snapshot);
}
