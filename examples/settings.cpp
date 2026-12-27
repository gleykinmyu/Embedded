#include "../config20/examples/save.hpp"
int main() {
    config_example::Source source{{42}, 1};
    config_example::Data copy{};
    if (source.snapshot(copy) != source.revision())
        return 1;
    source.current.value = 7;
    ++source.version;
    std::uint8_t bytes[1]{};
    io::MemoryStream output(bytes, 0);
    config_example::Codec codec;
    if (!codec.encode(output, copy, nullptr))
        return 2;
    io::MemoryStream input{io::ConstBytes{bytes}};
    config_example::Data restored{};
    if (!codec.decode(input, restored, nullptr))
        return 3;
    return restored.value == 42 ? 0 : 4;
}
