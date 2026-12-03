#include "boot_diag.h"

#include "esp_system.h"

namespace {

esp_reset_reason_t s_reset_reason = ESP_RST_UNKNOWN;

const char *reasonText(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:
        return "poweron";
    case ESP_RST_EXT:
        return "ext";
    case ESP_RST_SW:
        return "sw";
    case ESP_RST_PANIC:
        return "panic";
    case ESP_RST_INT_WDT:
        return "int_wdt";
    case ESP_RST_TASK_WDT:
        return "task_wdt";
    case ESP_RST_WDT:
        return "wdt";
    case ESP_RST_DEEPSLEEP:
        return "deepsleep";
    case ESP_RST_BROWNOUT:
        return "brownout";
    case ESP_RST_SDIO:
        return "sdio";
    default:
        return "unknown";
    }
}

} // namespace

void bootDiagInit()
{
    s_reset_reason = esp_reset_reason();
}

const char *bootDiagResetReasonText()
{
    return reasonText(s_reset_reason);
}