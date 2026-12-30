// Compile-only check. The board supplies its own IFirmwareUpdate and runtime.
#include <boot/update.hpp>
#ifdef __AVR__
template class boot::UpdateManager<64>;
static_assert(sizeof(boot::UpdateManager<64>) <= 84, "Check AVR SRAM usage");
#else
#include <boot/modbus.hpp>
template class boot::UpdateManager<128>;
template class boot::CompactChannel<128>;
template class boot::ModbusAdapter<128>;
bool pump(boot::CompactChannel<>& channel, uint32_t ms) {
    return channel.step([ms] { return ms; });
}
#endif
