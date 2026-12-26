#include <io/fs.hpp>
static_assert(sizeof(io::FileInfo::modified) == 8);
static_assert(sizeof(io::StreamOffset) == 4);
