// Standalone field smoke test, also buildable with avr-g++ -std=gnu++11.
#include <modbus/utf8.hpp>
using Caption = modbus::Utf8String<32>;
static uint16_t words[Caption::kWidth];
static volatile uint8_t result;
int main() {
    const char text[] = "AБВ9";
    const uint16_t incoming[] = {0xd0af};
    result = Caption::encode(words, text, sizeof(text)-1) &&
             words[0] == 0x41d0 && words[1] == 0x91d0 &&
             Caption::replace(words, incoming, 1) &&
             strcmp(Caption::decode(words).c_str(), "Я") == 0;
    return result ? 0 : 1;
}
