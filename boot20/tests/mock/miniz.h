#pragma once
// Protocol double for the wrapper's state-machine tests. Each byte expands
// into that many bytes, and zero represents a complete stream trailer.
#include <cstddef>
#include <cstdint>
#include <cstring>
constexpr unsigned TINFL_LZ_DICT_SIZE = 8, TINFL_FLAG_PARSE_ZLIB_HEADER = 1,
                   TINFL_FLAG_HAS_MORE_INPUT = 2;
enum tinfl_status {
    TINFL_STATUS_FAILED = -1,
    TINFL_STATUS_DONE,
    TINFL_STATUS_NEEDS_MORE_INPUT,
    TINFL_STATUS_HAS_MORE_OUTPUT
};
struct tinfl_decompressor {
    unsigned left;
};
inline void tinfl_init(tinfl_decompressor* s) {
    s->left = 0;
}
inline auto tinfl_decompress(tinfl_decompressor* s, const uint8_t* src, size_t* in, uint8_t*,
                             uint8_t* dst, size_t* out, unsigned flags) {
    if (flags != (TINFL_FLAG_HAS_MORE_INPUT | TINFL_FLAG_PARSE_ZLIB_HEADER))
        return TINFL_STATUS_FAILED;
    const auto n = *in, room = *out;
    *in = *out = 0;
    while (s->left || *in < n) {
        if (!s->left) {
            s->left = src[(*in)++];
            if (!s->left)
                return TINFL_STATUS_DONE;
        }
        if (*out == room)
            return TINFL_STATUS_HAS_MORE_OUTPUT;
        dst[(*out)++] = 42;
        --s->left;
    }
    return TINFL_STATUS_NEEDS_MORE_INPUT;
}
