#include <mem/range.hpp>

using mem::Range;
static_assert(Range<>{}.empty());
static_assert(Range<>{}.fits(0));
static_assert(Range<>{10, 2}.fits(12));
static_assert(!Range<>{10, 2}.fits(11));
static_assert(!Range<>{13, 0}.fits(12));
static_assert(Range<std::uint8_t>{254, 7}.end() == 261);
static_assert(!Range<std::size_t>{std::size_t(-1), 2}.fits(std::size_t(-1)));
static_assert(sizeof(Range<std::uint8_t>) == 2);
static_assert(std::is_standard_layout_v<Range<>>);

int main() {
}
