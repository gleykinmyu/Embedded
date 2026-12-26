#include <io/fs/fs.hpp>
static_assert(sizeof(io::fs::FileInfo::modified) == 8);
static_assert(sizeof(io::StreamOffset) == 4);
