#include <stm32f4/usb_cdc.hpp>
#include <cdc_fixture.hpp>
#include <array>
#include <type_traits>

static_assert(std::is_final_v<stm32f4::UsbCdcStream>);
static_assert(!std::is_copy_constructible_v<stm32f4::UsbCdcStream>);
static uint32_t now;
extern "C" uint32_t HAL_GetTick(void) {
    return now;
}
void fake_dispatch() {
    assert(enabled && !basepri);
}

int main() {
    io::IByteStream& port = stream;
    fake_register = USBD_FAIL;
    assert(stm32f4_cdc_start() && !enabled);
    assert(port.sync() == Status::IoError && stm32f4_cdc_take_notification());
    assert(stm32f4_cdc_service());
    fake_register = USBD_OK;
    now = 300;
    assert(!stm32f4_cdc_service() && enabled);
    fake_resets = 0;
    assert(port.sync() == Status::NotOpen);
    assert(port.read({}).status == Status::Ok && port.write({}).status == Status::Ok);
    stm32f4_cdc_irq();
    assert(stm32f4_cdc_pending() && stm32f4_cdc_take_notification());
    assert(!stm32f4_cdc_pending());
    connect();
    std::array<uint8_t, 65> bytes{};
    bytes[63] = 0xff;
    assert(port.read(bytes).status == Status::WouldBlock);
    auto r = port.write(bytes);
    assert(r.status == Status::WouldBlock && r.value == 64 && length == 64);
    bytes[63] = 0;
    assert(tx[63] == 0xff && port.sync() == Status::WouldBlock);
    assert(port.write(bytes).value == 0 && tx[63] == 0xff);
    // A busy IN endpoint does not prevent binary OUT traffic.
    packet(std::string_view("a\0b", 3));
    auto ready = stream.readiness();
    assert(ready.readable && !ready.writable);
    r = port.read({bytes.data(), 2});
    assert(r.status == Status::Ok && r.value == 2 && bytes[0] == 'a' && !bytes[1]);
    assert(!fake_arms && stream.readiness().readable);
    r = port.read(bytes);
    assert(r.value == 1 && bytes[0] == 'b' && fake_arms == 1);
    complete();
    assert(port.sync() == Status::Ok);
    r = port.write({bytes.data() + 64, 1});
    assert(r.status == Status::Ok && r.value == 1);
    complete();
    packet("old");
    dtr(false);
    dtr(true);
    assert(port.read(bytes).status == Status::NotOpen);
    assert(port.write(bytes).status == Status::NotOpen);
    assert(stream.updateSession() && !stream.updateSession());
    assert(port.read(bytes).status == Status::WouldBlock);
    fake_tx = HAL_ERROR;
    assert(port.write(bytes).status == Status::IoError);
    assert(stm32f4_cdc_service() && !enabled);
    now += 299;
    assert(stm32f4_cdc_service() && !fake_resets);
    ++now;
    assert(!stm32f4_cdc_service() && fake_resets == 1 && enabled);
    assert(port.sync() == Status::NotOpen);
}

static_assert(std::is_same_v<stm32f4::CdcStream, stm32f4::UsbCdcStream>);
