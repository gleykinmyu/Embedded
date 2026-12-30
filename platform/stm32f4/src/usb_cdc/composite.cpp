#include <stm32f4/usb_composite.hpp>
#include "usbd_msc.h"

namespace stm32f4 {
static UsbComposite* device;
io::Status UsbComposite::start() noexcept {
    using namespace io;
    if (device)
        return Status::AccessDenied;
    if (bool(async_.begin) != bool(async_.poll))
        return Status::InvalidArgument;
    auto layout = disk_.layout();
    if (layout.status != Status::Ok)
        return layout.status;
    if (layout.value.blockSize != blockSize || !layout.value.blockCount)
        return Status::InvalidArgument;
    blocks_ = layout.value.blockCount;
    device = this;
    if (stm32f4_cdc_start())
        return Status::Ok;
    device = nullptr;
    return Status::IoError;
}

struct MscBridge {
    enum class State { Idle, Reading, Writing, Draining };
    static inline State state{};
    static int8_t submit(bool write, uint8_t* data, uint32_t first, uint16_t blocks) {
        const auto& backend = device->async_;
        if (backend.begin(backend.context, write, first,
                          {data, blocks * UsbComposite::blockSize}) != io::Status::Ok)
            return -1;
        state = write ? State::Writing : State::Reading;
        return 0;
    }
    static int poll() {
        if (state == State::Idle)
            return 0;
        const auto& backend = device->async_;
        const auto status = backend.poll(backend.context, state == State::Draining);
        if (status == io::Status::WouldBlock)
            return 0;
        const auto previous = state;
        state = State::Idle;
        if (previous == State::Draining)
            return 0;
        if (status != io::Status::Ok)
            return -1;
        if (previous == State::Writing)
            device->dirty_ = true;
        return 1;
    }
    static int8_t ready(uint8_t lun) {
        if (state != State::Idle || lun || !device ||
            device->event() != UsbComposite::Event::Online)
            return -1;
        auto state = device->disk_.state();
        return (state == io::block::State::Ready || state == io::block::State::ReadOnly) ? 0 : -1;
    }
    static int8_t capacity(uint8_t lun, uint32_t* blocks, uint16_t* size) {
        if (ready(lun))
            return -1;
        *blocks = device->blocks_;
        *size = UsbComposite::blockSize;
        return 0;
    }
    static int8_t protectedMedia(uint8_t lun) {
        return ready(lun) || device->access_ == UsbComposite::Access::ReadOnly ||
                       device->disk_.state() == io::block::State::ReadOnly
                   ? 1
                   : 0;
    }
    static bool valid(uint8_t lun, uint32_t a, uint16_t n) {
        return !ready(lun) && n && a < device->blocks_ && n <= device->blocks_ - a;
    }
    static int8_t read(uint8_t lun, uint8_t* p, uint32_t a, uint16_t n) {
        if (__get_IPSR() || !valid(lun, a, n))
            return -1;
        if (device->async_.begin)
            return submit(false, p, a, n);
        return device->disk_.read(a, {p, n * UsbComposite::blockSize}, 250) == io::Status::Ok ? 0
                                                                                              : -1;
    }
    static int8_t write(uint8_t lun, uint8_t* p, uint32_t a, uint16_t n) {
        if (__get_IPSR() || !valid(lun, a, n) || protectedMedia(lun) || !device->enabled())
            return -1;
        if (device->async_.begin)
            return submit(true, p, a, n);
        if (device->disk_.write(a, {p, n * UsbComposite::blockSize}, 100) != io::Status::Ok)
            return -1;
        device->dirty_ = true;
        return 0;
    }
    static int8_t maxLun() { return 0; }
    static void eject() {
        if (ready(0))
            return;
        device->event_ =
            device->enabled() ? UsbComposite::Event::Ejected : UsbComposite::Event::Discarded;
    }
};
}
using stm32f4::MscBridge;
extern "C" {
bool stm32f4_msc_inflight(void) {
    return MscBridge::state != MscBridge::State::Idle;
}
bool stm32f4_msc_pending(void) {
    return MscBridge::state == MscBridge::State::Reading ||
           MscBridge::state == MscBridge::State::Writing;
}
void stm32f4_msc_cancel(void) {
    if (stm32f4_msc_pending())
        MscBridge::state = MscBridge::State::Draining;
}
int stm32f4_msc_poll(void) {
    return MscBridge::poll();
}
static int8_t inquiry[] = {0,   0x80 - 256, 2,   2,   31,  0,   0,   0,   'E', 'm', 'b', 'e',
                           'd', 'd',        'e', 'd', 'U', 'S', 'B', ' ', 'D', 'i', 's', 'k',
                           ' ', ' ',        ' ', ' ', ' ', ' ', ' ', ' ', '0', '0', '0', '1'};
USBD_StorageTypeDef stm32f4_msc_storage = {
    MscBridge::ready, MscBridge::capacity, MscBridge::ready,  MscBridge::protectedMedia,
    MscBridge::read,  MscBridge::write,    MscBridge::maxLun, inquiry};
void stm32f4_msc_in_complete(USBD_HandleTypeDef* dev) {
    auto* m = static_cast<USBD_MSC_BOT_HandleTypeDef*>(dev->pClassDataCmsit[1]);
    // Freeze only on completion of the successful START STOP UNIT status packet.
    if (m && m->cbw.CB[0] == 0x1b && (m->cbw.CB[4] & 3) == 2 && !m->csw.bStatus &&
        m->bot_state == USBD_BOT_IDLE)
        MscBridge::eject();
}
}
