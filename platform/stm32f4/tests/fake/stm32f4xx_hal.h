#pragma once
#include <cstdint>

// Only the CubeF4 polling surface used by sd.cpp. Real headers are checked by sd407.
using std::uint32_t;
enum HAL_StatusTypeDef { HAL_OK, HAL_ERROR, HAL_TIMEOUT };
enum : uint32_t {
    HAL_SD_STATE_RESET = 0,
    HAL_SD_ERROR_NONE = 0,
    HAL_SD_ERROR_TIMEOUT = 1,
    HAL_SD_ERROR_CMD_RSP_TIMEOUT = 2,
    HAL_SD_ERROR_DATA_TIMEOUT = 4,
    HAL_SD_ERROR_CMD_CRC_FAIL = 8,
    HAL_SD_ERROR_DATA_CRC_FAIL = 16,
    HAL_SD_ERROR_COM_CRC_FAILED = 32,
    HAL_SD_CARD_TRANSFER = 4,
    HAL_SD_CARD_SENDING = 5,
    HAL_SD_CARD_RECEIVING = 6,
    HAL_SD_CARD_PROGRAMMING = 7,
    SDIO_CLOCK_BYPASS_DISABLE = 0,
    SDIO_HARDWARE_FLOW_CONTROL_DISABLE = 0,
    SDIO_BUS_WIDE_1B = 0,
    SDIO_BUS_WIDE_4B = 1,
    SDMMC_CMD_SEND_STATUS = 13,
    SDIO_RESPONSE_SHORT = 1,
    SDIO_WAIT_NO = 0,
    SDIO_CPSM_ENABLE = 1,
    SDIO_CMDTIMEOUT = 5000,
    SDMMC_MAX_DATA_LENGTH = 0x01ffffff
};
struct SDIO_TypeDef {
    uint32_t STA, RESP1;
};
inline SDIO_TypeDef port{};
inline auto* const SDIO = &port;
struct SD_HandleTypeDef {
    SDIO_TypeDef* Instance = SDIO;
    struct {
        uint32_t BusWide, ClockBypass, HardwareFlowControl, ClockDiv;
    } Init;
    struct {
        uint32_t LogBlockSize, LogBlockNbr, RelCardAdd;
    } SdCard;
    uint32_t ErrorCode, State, CID[4];
};
struct SDIO_CmdInitTypeDef {
    uint32_t Argument, CmdIndex, Response, WaitForInterrupt, CPSM;
};
uint32_t HAL_GetTick();
HAL_StatusTypeDef HAL_SD_Init(SD_HandleTypeDef*);
HAL_StatusTypeDef HAL_SD_DeInit(SD_HandleTypeDef*);
HAL_StatusTypeDef HAL_SD_ConfigWideBusOperation(SD_HandleTypeDef*, uint32_t);
HAL_StatusTypeDef HAL_SD_ReadBlocks(SD_HandleTypeDef*, uint8_t*, uint32_t, uint32_t, uint32_t);
HAL_StatusTypeDef HAL_SD_WriteBlocks(SD_HandleTypeDef*, uint8_t*, uint32_t, uint32_t, uint32_t);
HAL_StatusTypeDef SDIO_SendCommand(SDIO_TypeDef*, SDIO_CmdInitTypeDef*);
uint32_t SDMMC_GetCmdResp1(SDIO_TypeDef*, uint8_t, uint32_t);
void resetPort();
#define __HAL_RCC_SDIO_FORCE_RESET() resetPort()
#define __HAL_RCC_SDIO_RELEASE_RESET() ((void)0)
#define SDIO_STA_STBITERR (1u << 9)
void HAL_Delay(uint32_t);
uint32_t SDMMC_CmdAppCommand(SDIO_TypeDef*, uint32_t);
extern "C" uint32_t embedded_sd_cmd55(SDIO_TypeDef*, uint32_t);
