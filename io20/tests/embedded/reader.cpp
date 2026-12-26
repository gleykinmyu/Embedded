// Standalone code-size and instruction-count probe. Compile separately from the test suite.
#include <io/buffer.hpp>

#ifndef CHUNK
#define CHUNK 32
#endif
static_assert(CHUNK > 0 && 512 % CHUNK == 0);

std::uint8_t data[512], out[CHUNK];
io::MemoryStream input{io::ConstBytes{data}};
io::StaticBufferedReader<128> obj{input};

[[gnu::noinline]] unsigned readBlock(io::IByteReader &reader) {
    auto r = reader.read(out);
    return r ? r.value : 0;
}

[[gnu::noinline]] unsigned step(unsigned) {
    unsigned sum = 0;
    (void)input.seek(0);
    for (unsigned j = 0; j < 512 / CHUNK; ++j) {
        sum += readBlock(obj);
        asm volatile("" : : "r"(&out) : "memory");
        sum += out[CHUNK < 32 ? 0 : j];
    }
    return sum;
}

volatile unsigned seed = 500000, sink;
int main() {
    sink = 0;
    sink = step(seed);
    return sink == 512 ? 0 : 1;
}
