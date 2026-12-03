#pragma once

#include <cstdint>

/** Word sizes для xTaskCreate (FreeRTOS stack depth в словах, не байтах). */
namespace app_tasks {

/** pt_health: шина, QID, bus_trace (192 B) и ESP_LOGI в ccam. */
constexpr uint32_t kPtHealthStackWords = 6144;

/** sess_wd: admitMotion → haltMotion / expireMotion по UART. */
constexpr uint32_t kSessWdStackWords = 4096;

} // namespace app_tasks