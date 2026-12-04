#include "boot_diag.h"
#include "cli_eth01.h"
#include "eth_lan8720.h"
#include "http_status.h"
#include "nvs_flash.h"
#include "ota_espota.h"
#include "ph350_ctrl.h"

#include "board_eth01.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "nvs.h"

static const char *TAG_BOOT = "boot";

namespace {

bool factory_rst_held()
{
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << PIN_FACTORY_RST;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;
    if (gpio_config(&io) != ESP_OK) {
        return false;
    }
    /* антидребезг: только если стабильно к земле */
    int low = 0;
    for (int i = 0; i < 10; ++i) {
        if (gpio_get_level(static_cast<gpio_num_t>(PIN_FACTORY_RST)) == 0) {
            ++low;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return low >= 8;
}

bool erase_nvs_ns(const char *ns)
{
    nvs_handle_t h{};
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_erase_all(h);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG_BOOT, "factory reset %s failed: %s", ns, esp_err_to_name(err));
    }
    return err == ESP_OK;
}

void maybe_factory_reset()
{
    if (!factory_rst_held()) {
        return;
    }
    const bool network_erased = erase_nvs_ns("eth01");
    const bool auth_erased = erase_nvs_ns("auth");
    const bool settings_erased = erase_nvs_ns("ph350");
    if (network_erased && auth_erased && settings_erased) {
        ESP_LOGW(TAG_BOOT, "GPIO%d LOW → factory defaults (IP/mask/auth/models)", PIN_FACTORY_RST);
    } else {
        ESP_LOGE(TAG_BOOT, "factory defaults incomplete");
    }
}

} // namespace

extern "C" void app_main(void) {
    bootDiagInit();
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs);

    maybe_factory_reset();

    static Ph350Ctrl pt;
    static EthLan8720 eth;
    ESP_ERROR_CHECK(pt.begin() ? ESP_OK : ESP_FAIL);
    static HttpStatus http(eth, pt);
    static CliEth01 cli(eth, http, pt);
    static OtaEspota ota;

    eth.begin(&http);
    ota.begin();
    cli.begin();
}
