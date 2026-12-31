#include <stm32f4/usb_composite.hpp>
#include "usbd_msc.h"
#include "usbd_msc_data.h"

namespace stm32f4 {
static UsbComposite* volumes[3];
io::Status UsbComposite::prepare() noexcept {
    using namespace io;
    if (bool(async_.begin) != bool(async_.poll))
        return Status::InvalidArgument;
    auto layout = disk_.layout();
    if (layout.status != Status::Ok)
        return layout.status;
    if (layout.value.blockSize != blockSize || !layout.value.blockCount)
        return Status::InvalidArgument;
    blocks_ = layout.value.blockCount;
    return Status::Ok;
}
io::Status UsbComposite::start(UsbComposite* second, UsbComposite* third) noexcept {
    using namespace io;
    if (volumes[0])
        return Status::AccessDenied;
    if (second && &second->disk_ == &disk_)
        return Status::InvalidArgument;
    if (third && (!second || &third->disk_ == &disk_ || &third->disk_ == &second->disk_))
        return Status::InvalidArgument;
#if defined(MSC_BOT_MAX_LUN) && MSC_BOT_MAX_LUN < 3
    if (third)
        return Status::Unsupported;
#endif
    auto status = prepare();
    if (status == Status::Ok && second)
        status = second->prepare();
    if (status == Status::Ok && third)
        status = third->prepare();
    if (status != Status::Ok)
        return status;
    volumes[0] = this;
    volumes[1] = second;
    volumes[2] = third;
    if (stm32f4_cdc_start())
        return Status::Ok;
    volumes[0] = volumes[1] = volumes[2] = nullptr;
    return Status::IoError;
}

bool UsbComposite::reinsert() noexcept {
    if (event() != Event::Ejected || !enabled() || prepare() != io::Status::Ok)
        return false;
    dirty_ = false;
    event_ = Event::Online;
    return true;
}

struct MscBridge {
    enum class State { Idle, Reading, Writing, Draining };
    static inline State state{};
    static inline UsbComposite* active{};
    static int8_t submit(UsbComposite* device, bool write, uint8_t* data, uint32_t first,
                         uint16_t blocks) {
        const auto& backend = device->async_;
        if (backend.begin(backend.context, write, first,
                          {data, blocks * UsbComposite::blockSize}) != io::Status::Ok)
            return -1;
        active = device;
        state = write ? State::Writing : State::Reading;
        return 0;
    }
    static int poll() {
        if (state == State::Idle)
            return 0;
        auto* device = active;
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
        if (state != State::Idle || lun >= 3 || !volumes[lun] ||
            volumes[lun]->event() != UsbComposite::Event::Online)
            return -1;
        auto state = volumes[lun]->disk_.state();
        return (state == io::block::State::Ready || state == io::block::State::ReadOnly) ? 0 : -1;
    }
    static int8_t capacity(uint8_t lun, uint32_t* blocks, uint16_t* size) {
        if (ready(lun))
            return -1;
        *blocks = volumes[lun]->blocks_;
        *size = UsbComposite::blockSize;
        return 0;
    }
    static int8_t protectedMedia(uint8_t lun) {
        // CubeF4 1.28.3 clears MODE SENSE(10) instead of MODE SENSE(6).
        // The shared response must not retain another LUN's protection bit.
        MSC_Mode_Sense6_data[2] &= 0x7f;
        if (lun >= 3 || !volumes[lun])
            return 1;
        return volumes[lun]->access_ == UsbComposite::Access::ReadOnly ||
               volumes[lun]->disk_.state() == io::block::State::ReadOnly;
    }
    static bool valid(uint8_t lun, uint32_t a, uint16_t n) {
        return !ready(lun) && n && a < volumes[lun]->blocks_ && n <= volumes[lun]->blocks_ - a;
    }
    static int8_t read(uint8_t lun, uint8_t* p, uint32_t a, uint16_t n) {
        if (__get_IPSR() || !valid(lun, a, n))
            return -1;
        auto* device = volumes[lun];
        if (device->async_.begin)
            return submit(device, false, p, a, n);
        return device->disk_.read(a, {p, n * UsbComposite::blockSize}, 250) == io::Status::Ok ? 0
                                                                                              : -1;
    }
    static int8_t write(uint8_t lun, uint8_t* p, uint32_t a, uint16_t n) {
        if (__get_IPSR() || !valid(lun, a, n) || protectedMedia(lun) || !volumes[lun]->enabled())
            return -1;
        auto* device = volumes[lun];
        if (device->async_.begin)
            return submit(device, true, p, a, n);
        if (device->disk_.write(a, {p, n * UsbComposite::blockSize}, 2000) != io::Status::Ok)
            return -1;
        device->dirty_ = true;
        return 0;
    }
    static int8_t maxLun() { return volumes[2] ? 2 : volumes[1] ? 1 : 0; }
    static void eject(uint8_t lun) {
        if (ready(lun))
            return;
        auto* device = volumes[lun];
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
static char inquiry[] = "\x00\x80\x02\x02\x1f\0\0\0"
                        "EmbeddedUSB Disk        0001"
                        "\x00\x80\x02\x02\x1f\0\0\0"
                        "EmbeddedUSB Disk 2      0001"
                        "\x00\x80\x02\x02\x1f\0\0\0"
                        "EmbeddedUSB Disk 3      0001";
static_assert(sizeof(inquiry) == 109);
USBD_StorageTypeDef stm32f4_msc_storage = {
    MscBridge::ready, MscBridge::capacity, MscBridge::ready,  MscBridge::protectedMedia,
    MscBridge::read,  MscBridge::write,    MscBridge::maxLun, reinterpret_cast<int8_t*>(inquiry)};
void stm32f4_msc_in_complete(USBD_HandleTypeDef* dev) {
    auto* m = static_cast<USBD_MSC_BOT_HandleTypeDef*>(dev->pClassDataCmsit[1]);
    // Freeze only on completion of the successful START STOP UNIT status packet.
    if (m && m->cbw.CB[0] == 0x1b && (m->cbw.CB[4] & 3) == 2 && !m->csw.bStatus &&
        m->bot_state == USBD_BOT_IDLE) {
        MscBridge::eject(m->cbw.bLUN);
        // Cube shares the medium flag. ready() tracks eject per LUN.
        // A single LUN can also be reinserted after local service.
        m->scsi_medium_state = 0;
    }
}
}
