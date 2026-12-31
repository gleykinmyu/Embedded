#pragma once
#include <io/block.hpp>
#include <ranges>

namespace io::fatfs {

struct Disk {
    block::IBlockDevice& device;
    misc::Millis timeoutMs;
    std::uint32_t eraseBlocks{1}; // Logical sectors per erase unit.
};

[[nodiscard]] const Disk* boundDisk(unsigned index) noexcept;

// Bind once before using FatFs. Index = physical drive. The immutable table
// and its devices must outlive all calls. The owner initializes each device.
[[nodiscard]] Status bind(std::span<const Disk> disks) noexcept;

// span<const Disk> also accepts a temporary owning container.
template<std::ranges::range R>
    requires(!std::ranges::borrowed_range<R>)
Status bind(R&&) = delete;

} // namespace io::fatfs
