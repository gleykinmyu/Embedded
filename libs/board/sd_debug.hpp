#pragma once

#include <cstdio>

#if defined(SD_DEBUG)
#  define SD_DBG(...) std::printf(__VA_ARGS__)
#else
#  define SD_DBG(...) ((void)0)
#endif
