// Compile with -DWITH_RESUME=0 and 1. BSS probes the manager, not the backend.
#include <boot/update.hpp>
#ifdef __AVR__
constexpr unsigned block = 64;
#else
#include <boot/modbus.hpp>
constexpr unsigned block = 128;
template class boot::CompactChannel<block, WITH_RESUME>;
template class boot::ModbusAdapter<block, WITH_RESUME>;
bool pump(boot::CompactChannel<block, WITH_RESUME>& link, uint32_t ms) {
    return link.step([ms] { return ms; });
}
#endif
template class boot::UpdateManager<block, WITH_RESUME>;
unsigned char measured_manager[sizeof(boot::UpdateManager<block, WITH_RESUME>)];
