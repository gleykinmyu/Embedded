#include <stm32f4/sd.hpp>
#include <cstring>

namespace stm32f4::sd {
using io::Status;
using io::block::State;
namespace {
// F407 has a single SDIO peripheral with one synchronous owner. The Cube SD
// translation unit routes CMD55 here. LL and calls outside init stay unchanged.
const timing::Timeout* initBudget{};
constexpr std::uint32_t kSector = 512;
constexpr std::uint32_t kReadyForData = 1u << 8;
constexpr std::uint32_t kStateShift = 9;
constexpr std::uint32_t kStateMask = 0xf;
constexpr std::uint32_t kRcaShift = 16;

} // namespace

Status Device::classify(HAL_StatusTypeDef rc, std::uint32_t error) noexcept {
    if (rc == HAL_TIMEOUT ||
        (error & (HAL_SD_ERROR_TIMEOUT | HAL_SD_ERROR_CMD_RSP_TIMEOUT | HAL_SD_ERROR_DATA_TIMEOUT)))
        return Status::Timeout;
    if (error &
        (HAL_SD_ERROR_CMD_CRC_FAIL | HAL_SD_ERROR_DATA_CRC_FAIL | HAL_SD_ERROR_COM_CRC_FAILED))
        return Status::DataError;
    return Status::IoError;
}

extern "C" std::uint32_t embedded_sd_cmd55(SDIO_TypeDef* port, std::uint32_t argument) {
    if (initBudget && initBudget->timedOut(HAL_GetTick()))
        return HAL_SD_ERROR_TIMEOUT;
    return SDMMC_CmdAppCommand(port, argument);
}

io::Result<io::block::Layout> Device::layout() const noexcept {
    if (state_ != State::Ready)
        return {Status::NotReady, {}};
    return {Status::Ok, {kSector, handle_.SdCard.LogBlockNbr}};
}

Status Device::fail(const Operation& op, Status status, bool polling) noexcept {
    auto* port = handle_.Instance;
    // F407 Cube maps a missing start bit on DAT[3:0] to DATA_TIMEOUT.
    // The STBITERR latch survives the generic static-flag clear on this part.
#if defined(SDIO_STA_STBITERR)
    if ((handle_.ErrorCode & HAL_SD_ERROR_DATA_TIMEOUT) && (port->STA & SDIO_STA_STBITERR))
        status = Status::DataError;
#endif
    failure_ = {op.phase, status,   handle_.ErrorCode,        port->STA, port->RESP1,
                op.first, op.count, HAL_GetTick() - op.start, polling};
    state_ = State::Fault;
    width_ = BusWidth::Inactive;
#if defined(SDIO_STA_STBITERR)
    if (op.widthProbe && (failure_.flags & SDIO_STA_STBITERR)) {
        // The card can still be shifting the single CMD17 response. Keep CK
        // running BEFORE resetting the host. Allow a whole sector plus CRC,
        // framing and trailing clocks at the board's 48 MHz SDIO source.
        constexpr std::uint32_t clocks = kSector * 8 / 4 + 32;
        constexpr std::uint32_t sourceKHz = 48000;
        const auto wireMs = (clocks * (handle_.Init.ClockDiv + 2) + sourceKHz - 1) / sourceKHz;
        const auto settle = wireMs < 2 ? 2u : wireMs;
        // One extra tick covers a partial first millisecond. Do not restart
        // if the caller cannot afford the complete settling interval.
        const auto left = op.remaining();
        if (left)
            HAL_Delay(left > settle ? settle : left - 1);
        if (!op.remaining()) {
            status = Status::Timeout;
            failure_.status = status;
        }
    }
#endif
    // Stop CPSM/DPSM without issuing more card commands on a suspect bus.
    __HAL_RCC_SDIO_FORCE_RESET();
    __HAL_RCC_SDIO_RELEASE_RESET();
    return status;
}

Status Device::initialize(misc::Millis timeout) noexcept {
    if (timeout > kMaxTimeout)
        return Status::InvalidArgument;
    if (state_ == State::Ready)
        return Status::Ok;
    if (state_ != State::Uninitialized || handle_.State != HAL_SD_STATE_RESET)
        return Status::NotReady;
    const auto& init = handle_.Init;
    if (handle_.Instance != SDIO ||
        (init.BusWide != SDIO_BUS_WIDE_1B && init.BusWide != SDIO_BUS_WIDE_4B) ||
        init.ClockBypass != SDIO_CLOCK_BYPASS_DISABLE ||
        init.HardwareFlowControl != SDIO_HARDWARE_FLOW_CONTROL_DISABLE || init.ClockDiv > 255u)
        return Status::InvalidArgument;
    if (!timeout)
        return Status::Timeout;
    Operation op{Phase::Initialize, timeout};
    if (policy_ == WidthPolicy::Automatic)
        return selectWidth(op);
    return startBus(op, init.BusWide == SDIO_BUS_WIDE_4B ? BusWidth::Four : BusWidth::One);
}

Status Device::selectWidth(Operation& op) noexcept {
    auto status = startBus(op, BusWidth::One);
    if (status != Status::Ok)
        return status;
    std::uint8_t reference[kSector], sample[kSector];
    const auto probe = [&](std::uint8_t* data, bool wide = false) {
        op.phase = Phase::Read;
        const auto left = op.remaining();
        if (!left)
            return fail(op, Status::Timeout);
        return transfer(Phase::Read, 0, data, kSector, left, wide ? Probe::Wide : Probe::Narrow);
    };
    status = probe(reference);
    if (status != Status::Ok)
        return status;
    std::uint32_t cid[4];
    std::memcpy(cid, handle_.CID, sizeof cid);
    const auto count = handle_.SdCard.LogBlockNbr;
    op.phase = Phase::ConfigureBus;
    if (!op.remaining())
        return fail(op, Status::Timeout);
    const auto rc = HAL_SD_ConfigWideBusOperation(&handle_, SDIO_BUS_WIDE_4B);
    status = rc == HAL_OK ? waitReady(op) : fail(op, classify(rc, handle_.ErrorCode));
    for (unsigned i = 0; status == Status::Ok && i < 3; ++i) {
        status = probe(sample, true);
        if (status == Status::Ok && std::memcmp(reference, sample, kSector))
            status = fail(op, Status::DataError);
    }
    if (status == Status::Ok) {
        width_ = BusWidth::Four;
        return status;
    }
    // The card may already have accepted ACMD6. Restart the whole session once.
    if (!op.remaining())
        return Status::Timeout;
    deinitialize();
    op.phase = Phase::Initialize;
    if (!op.remaining())
        return fail(op, Status::Timeout);
    status = startBus(op, BusWidth::One);
    if (status != Status::Ok)
        return status;
    if (count != handle_.SdCard.LogBlockNbr || std::memcmp(cid, handle_.CID, sizeof cid))
        return fail(op, Status::NotReady);
    status = probe(sample);
    if (status == Status::Ok && std::memcmp(reference, sample, kSector))
        return fail(op, Status::DataError);
    return status;
}

Status Device::startBus(Operation& op, BusWidth width) noexcept {
    handle_.ErrorCode = HAL_SD_ERROR_NONE;
    // Cube applies Init.BusWide to the host before ACMD6. Start both ends at 1 bit.
    const auto requestedWidth = handle_.Init.BusWide;
    handle_.Init.BusWide = SDIO_BUS_WIDE_1B;
    initBudget = &op.budget;
    auto rc = HAL_SD_Init(&handle_);
    initBudget = nullptr;
    handle_.Init.BusWide = requestedWidth;
    if (!op.remaining())
        return fail(op, Status::Timeout);
    if (rc != HAL_OK)
        return fail(op, classify(rc, handle_.ErrorCode));
    if (!handle_.SdCard.LogBlockNbr || handle_.SdCard.LogBlockSize != kSector)
        return fail(op, Status::Unsupported);

    if (width == BusWidth::Four) {
        op.phase = Phase::ConfigureBus;
        rc = HAL_SD_ConfigWideBusOperation(&handle_, requestedWidth);
        if (rc != HAL_OK)
            return fail(op, classify(rc, handle_.ErrorCode));
    }
    const auto result = waitReady(op);
    if (result == Status::Ok) {
        state_ = State::Ready;
        width_ = width;
    }
    return result;
}

void Device::deinitialize() noexcept {
    if (state_ != State::Uninitialized) {
        (void)HAL_SD_DeInit(&handle_);
        state_ = State::Uninitialized;
        width_ = BusWidth::Inactive;
    }
}

Status Device::checkReady(const Operation& op) noexcept {
    SDIO_CmdInitTypeDef cmd{};
    cmd.Argument = handle_.SdCard.RelCardAdd << kRcaShift;
    cmd.CmdIndex = SDMMC_CMD_SEND_STATUS;
    cmd.Response = SDIO_RESPONSE_SHORT;
    cmd.WaitForInterrupt = SDIO_WAIT_NO;
    cmd.CPSM = SDIO_CPSM_ENABLE;
    auto* port = handle_.Instance;
    const auto left = op.remaining();
    if (!left)
        return fail(op, Status::Timeout, true);
    // HAL_SD_GetCardState hardcodes SDIO_CMDTIMEOUT for CMD13.
    if (SDIO_SendCommand(port, &cmd) != HAL_OK)
        return fail(op, Status::IoError, true);
    const auto error = SDMMC_GetCmdResp1(port, SDMMC_CMD_SEND_STATUS,
                                         left < SDIO_CMDTIMEOUT ? left : SDIO_CMDTIMEOUT);
    if (error) {
        handle_.ErrorCode = error;
        return fail(op, classify(HAL_ERROR, error), true);
    }
    if (!op.remaining())
        return fail(op, Status::Timeout, true);
    const auto response = port->RESP1;
    const auto cardState = (response >> kStateShift) & kStateMask;
    if (cardState == HAL_SD_CARD_TRANSFER && (response & kReadyForData))
        return Status::Ok;
    if (cardState != HAL_SD_CARD_PROGRAMMING && cardState != HAL_SD_CARD_RECEIVING &&
        cardState != HAL_SD_CARD_SENDING && cardState != HAL_SD_CARD_TRANSFER)
        return fail(op, Status::IoError, true);
    return Status::WouldBlock;
}

Status Device::waitReady(const Operation& op, void (*pause)() noexcept) noexcept {
    unsigned fastPolls = 3;
    for (;;) {
        const auto status = checkReady(op);
        if (status != Status::WouldBlock)
            return status;
        if (pause && (!fastPolls || --fastPolls == 0) && op.remaining() > 1)
            pause();
    }
}

Status Device::sync(misc::Millis timeout) noexcept {
    if (timeout > kMaxTimeout)
        return Status::InvalidArgument;
    if (state_ != State::Ready)
        return Status::NotReady;
    if (!timeout)
        return Status::Timeout;
    return waitReady(Operation{Phase::Sync, timeout});
}

Status Device::transfer(Phase phase, io::block::Address first, std::uint8_t* data,
                        std::size_t bytes, misc::Millis timeout, Probe probe) noexcept {
    if (timeout > kMaxTimeout || !bytes || bytes % kSector)
        return Status::InvalidArgument;
    if (state_ != State::Ready)
        return Status::NotReady;
    const auto blocks = bytes / kSector;
    const auto capacity = handle_.SdCard.LogBlockNbr;
    if (first >= capacity || blocks > capacity - first)
        return Status::OutOfRange;
    if (bytes > SDMMC_MAX_DATA_LENGTH)
        return Status::Unsupported;
    if (!timeout)
        return Status::Timeout;
    Operation op{phase, timeout, first, static_cast<std::uint32_t>(blocks)};
    op.widthProbe = probe == Probe::Wide;
    // Width selection interleaves SCR polling and sector probes. Keep the
    // existing polling sequence intact until the final width is established.
    if (dma_ && probe == Probe::None)
        return runDma_(*this, op, data);
    const auto rc = phase == Phase::Read
                        ? HAL_SD_ReadBlocks(&handle_, data, first, op.count, timeout)
                        : HAL_SD_WriteBlocks(&handle_, data, first, op.count, timeout);
    if (rc != HAL_OK)
        return fail(op, classify(rc, handle_.ErrorCode));
    return waitReady(op);
}

Status Device::read(io::block::Address first, io::Bytes dest, misc::Millis timeout) noexcept {
    return transfer(Phase::Read, first, dest.data(), dest.size(), timeout);
}

Status Device::write(io::block::Address first, io::ConstBytes src, misc::Millis timeout) noexcept {
    // CubeF4 polling write takes a mutable pointer but only reads the bytes.
    return transfer(Phase::Write, first, const_cast<std::uint8_t*>(src.data()), src.size(),
                    timeout);
}
} // namespace stm32f4::sd
