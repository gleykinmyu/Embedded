#include <boot/channel.hpp>
#include <boot/single_slot.hpp>

// Compile-only portability check. No ESP-IDF runtime or Flash access.
template class boot::UpdateManager<128>;
template class boot::Compact<128>;
template class boot::CompactChannel<128>;

bool pollChannel(boot::CompactChannel<>& channel, std::uint32_t now) {
    return channel.step([now] { return now; });
}
