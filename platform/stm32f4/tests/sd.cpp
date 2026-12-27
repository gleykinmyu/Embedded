#include <stm32f4/sd.hpp>
#include "diskio.hpp"
#include <diskio.h>
#include <array>
#include <cassert>
#include <cstring>

namespace {
uint32_t tick = 0xfffffffcu, resets, starts, widths, writes, polls, lastWait, busy, commandError;
bool rejectWidth, failWrite, missingStart, wide, corrupt, swapCard;
unsigned probes, delays, delayMs, delayReset, cmd55Calls;
bool stuckPowerOn;
unsigned stallAtStart;
std::array<uint8_t, 4096> media{};
}

uint32_t HAL_GetTick() {
    return tick;
}
void HAL_Delay(uint32_t ms) {
    ++delays;
    delayMs = ms;
    delayReset = resets;
    tick += ms + 1;
}
uint32_t SDMMC_CmdAppCommand(SDIO_TypeDef*, uint32_t) {
    ++cmd55Calls;
    ++tick;
    return HAL_SD_ERROR_NONE;
}
void resetPort() {
    ++resets;
    port = {};
}
HAL_StatusTypeDef HAL_SD_Init(SD_HandleTypeDef* h) {
    assert(h->Init.BusWide == SDIO_BUS_WIDE_1B);
    ++starts;
    if (stuckPowerOn || starts == stallAtStart) {
        for (unsigned i = 0; i < 65535; ++i) {
            h->ErrorCode = embedded_sd_cmd55(h->Instance, 0);
            if (h->ErrorCode)
                return HAL_ERROR;
        }
        return HAL_ERROR;
    }
    wide = false;
    if (swapCard)
        ++h->CID[0];
    h->State = 1;
    h->SdCard = {512, 8, 42};
    tick += 3;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_SD_DeInit(SD_HandleTypeDef* h) {
    h->State = HAL_SD_STATE_RESET;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_SD_ConfigWideBusOperation(SD_HandleTypeDef* h, uint32_t width) {
    ++widths;
    wide = true;
    assert(width == SDIO_BUS_WIDE_4B);
    if (rejectWidth) {
        h->ErrorCode = HAL_SD_ERROR_CMD_RSP_TIMEOUT;
        return HAL_ERROR;
    }
    return HAL_OK;
}
HAL_StatusTypeDef HAL_SD_ReadBlocks(SD_HandleTypeDef* h, uint8_t* dest, uint32_t first,
                                    uint32_t count, uint32_t timeout) {
    if (first == 0) {
        assert(count == 1 && timeout > 0);
        ++probes;
        std::memcpy(dest, media.data(), 512);
        if (wide && corrupt)
            dest[0] ^= 1;
        if (!wide || !missingStart)
            return HAL_OK;
    } else
        assert(timeout == 10 && first == 6 && count == 2);
    if (missingStart) {
        h->ErrorCode = HAL_SD_ERROR_DATA_TIMEOUT;
        port.STA = SDIO_STA_STBITERR;
        return HAL_ERROR;
    }
    std::memcpy(dest, media.data() + first * 512, count * 512);
    tick += 2;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_SD_WriteBlocks(SD_HandleTypeDef* h, uint8_t* data, uint32_t first,
                                     uint32_t count, uint32_t timeout) {
    assert(timeout == 10 && first == 6 && count == 2);
    ++writes;
    if (failWrite) {
        h->ErrorCode = HAL_SD_ERROR_DATA_CRC_FAIL;
        port.STA = 77;
        return HAL_ERROR;
    }
    std::memcpy(media.data() + first * 512, data, count * 512);
    tick += 4;
    return HAL_OK;
}
HAL_StatusTypeDef SDIO_SendCommand(SDIO_TypeDef*, SDIO_CmdInitTypeDef* cmd) {
    assert(cmd->Argument == (42u << 16) && cmd->CmdIndex == 13);
    ++polls;
    return HAL_OK;
}
uint32_t SDMMC_GetCmdResp1(SDIO_TypeDef* p, uint8_t cmd, uint32_t timeout) {
    assert(cmd == 13 && timeout && timeout <= 5000);
    lastWait = timeout;
    ++tick;
    p->RESP1 = busy ? (7u << 9) : ((4u << 9) | 256u);
    if (busy)
        --busy;
    return commandError;
}

int main() {
    using stm32f4::sd::Phase;
    using io::Status;
    using io::block::State;
    static SD_HandleTypeDef handle{};
    static stm32f4::sd::Device card{handle};
    static constexpr std::array disks{io::fatfs::Disk{card, 10}};
    assert(io::fatfs::bind(disks) == Status::Ok);
    assert(disk_initialize(0) == STA_NOINIT && !starts);
    assert(card.initialize(0) == Status::Timeout && !starts);
    assert(card.initialize(20) == Status::Ok && tick == 0 && !widths);
    assert(card.layout().value.capacity() == 4096);
    assert(card.busWidth() == stm32f4::sd::BusWidth::One);
    assert(disk_initialize(0) == 0 && starts == 1 && polls == 1);
    uint8_t src[1025]{}, dst[1025]{};
    src[1] = 42;
    src[1024] = 99;
    assert(card.write(0, src, 10) == Status::InvalidArgument);
    assert(card.read(7, {dst, 1024}, 10) == Status::OutOfRange);
    assert(card.sync(0) == Status::Timeout && polls == 1);
    busy = 2;
    assert(disk_write(0, src + 1, 6, 2) == RES_OK && lastWait == 4 && writes == 1);
    assert(disk_read(0, dst + 1, 6, 2) == RES_OK && lastWait == 8);
    assert(!std::memcmp(src, dst, sizeof src));
    assert(disk_ioctl(0, CTRL_SYNC, nullptr) == RES_OK);
    busy = 20;
    assert(disk_write(0, src + 1, 6, 2) == RES_ERROR);
    const auto& failure = card.lastFailure();
    assert(failure.phase == Phase::Write && failure.pollingStatus && failure.elapsedMs == 10);
    assert(failure.first == 6 && failure.count == 2 && failure.status == Status::Timeout);
    assert(!card.layout() && resets == 1 && writes == 2);
    assert(card.initialize(100) == Status::NotReady && disk_initialize(0) == STA_NOINIT);
    assert(disk_write(0, src + 1, 6, 2) == RES_NOTRDY && writes == 2 && starts == 1);
    card.deinitialize();
    busy = 0;
    handle.Init.BusWide = SDIO_BUS_WIDE_4B;
    rejectWidth = true;
    assert(card.initialize(20) == Status::Timeout && widths == 1);
    assert(failure.phase == Phase::ConfigureBus && card.state() == State::Fault);
    assert(handle.Init.BusWide == SDIO_BUS_WIDE_4B && starts == 2);
    card.deinitialize();
    rejectWidth = false;
    assert(card.initialize(20) == Status::Ok && widths == 2);
    assert(card.busWidth() == stm32f4::sd::BusWidth::Four);
    failWrite = true;
    assert(card.write(6, {src, 1024}, 10) == Status::DataError && writes == 3);
    assert(failure.flags == 77 && !failure.pollingStatus && resets == 3);
    card.deinitialize();
    assert(card.initialize(2) == Status::Timeout && failure.phase == Phase::Initialize);
    card.deinitialize();
    assert(card.initialize(20) == Status::Ok);
    missingStart = true;
    assert(card.read(6, {dst, 1024}, 10) == Status::DataError);
    assert(failure.phase == Phase::Read && failure.flags == SDIO_STA_STBITERR);
    assert(failure.halError == HAL_SD_ERROR_DATA_TIMEOUT);
    card.deinitialize();
    assert(card.initialize(20) == Status::Ok);
    commandError = HAL_SD_ERROR_CMD_RSP_TIMEOUT;
    assert(card.sync(9000) == Status::Timeout && lastWait == 5000);
    assert(failure.halError == commandError && failure.phase == Phase::Sync);
    card.deinitialize();
    using namespace stm32f4::sd;
    SD_HandleTypeDef other{};
    Device automatic{other, WidthPolicy::Automatic};
    commandError = 0;
    missingStart = false;
    auto before = writes;
    assert(automatic.initialize(50) == Status::Ok && automatic.busWidth() == BusWidth::Four &&
           probes == 4);
    automatic.deinitialize();
    assert(automatic.busWidth() == BusWidth::Inactive);
    missingStart = true;
    assert(automatic.initialize(50) == Status::Ok && automatic.busWidth() == BusWidth::One);
    assert(automatic.lastFailure().flags == SDIO_STA_STBITERR);
    assert(delays == 1 && delayMs == 2 && delayReset + 1 == resets);
    automatic.deinitialize();
    const auto started = tick;
    const auto attempts = starts;
    assert(automatic.initialize(8) == Status::Timeout);
    assert(tick - started == 8 && starts == attempts + 1 &&
           automatic.busWidth() == BusWidth::Inactive);
    automatic.deinitialize();
    other.Init.ClockDiv = 238;
    assert(automatic.initialize(50) == Status::Ok && delayMs == 6);
    other.Init.ClockDiv = 0;
    automatic.deinitialize();
    missingStart = false;
    corrupt = true;
    assert(automatic.initialize(50) == Status::Ok && automatic.busWidth() == BusWidth::One);
    automatic.deinitialize();
    corrupt = false;
    rejectWidth = true;
    assert(automatic.initialize(50) == Status::Ok && automatic.busWidth() == BusWidth::One);
    automatic.deinitialize();
    swapCard = true;
    assert(automatic.initialize(50) == Status::NotReady &&
           automatic.busWidth() == BusWidth::Inactive);
    assert(automatic.state() == State::Fault && writes == before);
    automatic.deinitialize();
    assert(automatic.initialize(6) == Status::Timeout &&
           automatic.busWidth() == BusWidth::Inactive);
    automatic.deinitialize();
    stuckPowerOn = true;
    tick = 0xfffffff0;
    assert(automatic.initialize(32) == Status::Timeout && cmd55Calls == 32 && tick == 16);
    assert(automatic.lastFailure().elapsedMs == 32 &&
           automatic.lastFailure().phase == Phase::Initialize);
    assert(embedded_sd_cmd55(SDIO, 0) == HAL_SD_ERROR_NONE);
    automatic.deinitialize();
    swapCard = stuckPowerOn = rejectWidth = false;
    missingStart = true;
    const auto startFallbackTest = tick;
    stallAtStart = starts + 2;
    assert(automatic.initialize(40) == Status::Timeout);
    assert(starts == stallAtStart && tick - startFallbackTest == 40);
    assert(automatic.busWidth() == BusWidth::Inactive);
    assert(automatic.lastFailure().halError == HAL_SD_ERROR_TIMEOUT);
}
