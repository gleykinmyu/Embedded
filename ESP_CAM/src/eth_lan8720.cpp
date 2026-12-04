#include "eth_lan8720.h"

#include <stdio.h>
#include <string.h>

#include "board_eth01.h"
#include "driver/gpio.h"
#include "esp_eth_mac_esp.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_setup_core.hpp"
#include "http_status.h"
#include "nvs.h"
#include "ota_busy.h"

static const char *TAG = "eth";

#define ETH_TO_IP4(octets) ESP_IP4TOADDR(octets)

namespace {

constexpr char kNvsNs[] = "eth01";
constexpr char kKeyCfg[] = "ipv4";
constexpr char kKeyIp[] = "ip";
constexpr char kKeyMask[] = "mask";
constexpr char kKeyGw[] = "gw";
constexpr char kKeyDns[] = "dns";

void fmt_ip4(char *buf, size_t len, uint32_t addr) {
    esp_ip4_addr_t a{};
    a.addr = addr;
    snprintf(buf, len, IPSTR, IP2STR(&a));
}

// A CLI update may wait for HTTP to stop. Competing writers return immediately.
class ConfigWrite {
public:
    explicit ConfigWrite(std::atomic_flag &busy) : busy_(busy), acquired_(!busy_.test_and_set()) {}
    ~ConfigWrite() {
        if (acquired_) {
            busy_.clear();
        }
    }

    ConfigWrite(const ConfigWrite &) = delete;
    ConfigWrite &operator=(const ConfigWrite &) = delete;

    bool acquired() const { return acquired_; }

private:
    std::atomic_flag &busy_;
    const bool acquired_;
};

} // namespace

void EthLan8720::phy_power(bool on) {
    gpio_set_level(static_cast<gpio_num_t>(PIN_ETH_PHY_POWER), on ? 1 : 0);
}

bool EthLan8720::apply_static_ip(const Config &cfg) {
    if (netif_ == nullptr) {
        return false;
    }
    (void)esp_netif_dhcpc_stop(netif_);
    esp_netif_ip_info_t ip_info = {};
    ip_info.ip.addr = cfg.ip;
    ip_info.gw.addr = cfg.gw;
    ip_info.netmask.addr = cfg.mask;
    if (esp_netif_set_ip_info(netif_, &ip_info) != ESP_OK) {
        return false;
    }

    esp_netif_dns_info_t dns = {};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = cfg.dns;
    (void)esp_netif_set_dns_info(netif_, ESP_NETIF_DNS_MAIN, &dns);
    portENTER_CRITICAL(&live_mux_);
    live_cfg_ = cfg;
    got_ip_ = link_up_;
    portEXIT_CRITICAL(&live_mux_);
    return true;
}

void EthLan8720::copyLive(Live &out) const {
    Config live{};
    uint8_t mac[6] = {};
    portENTER_CRITICAL(&live_mux_);
    const bool link = link_up_;
    if (got_ip_) {
        live = live_cfg_;
    }
    memcpy(mac, mac_, sizeof(mac));
    portEXIT_CRITICAL(&live_mux_);

    out.link = link;
    fmt_ip4(out.address, sizeof(out.address), live.ip);
    fmt_ip4(out.mask, sizeof(out.mask), live.mask);
    fmt_ip4(out.gateway, sizeof(out.gateway), live.gw);
    snprintf(out.mac, sizeof(out.mac), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3],
             mac[4], mac[5]);
}

bool EthLan8720::apply_now(const Config &cfg) {
    if (http_) {
        http_->stop();
    }
    const bool applied = apply_static_ip(cfg);
    if (http_ && link_up()) {
        http_->start();
    }
    return applied;
}

void EthLan8720::load() {
    nvs_handle_t h{};
    if (nvs_open(kNvsNs, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    Config stored{};
    size_t size = sizeof(stored);
    if (nvs_get_blob(h, kKeyCfg, &stored, &size) == ESP_OK && size == sizeof(stored)) {
        cfg_ = stored;
    } else {
        // Compatibility with firmware that stored the four fields separately.
        uint32_t v = 0;
        if (nvs_get_u32(h, kKeyIp, &v) == ESP_OK && v != 0 && v != 0xFFFFFFFFu) {
            cfg_.ip = v;
        }
        if (nvs_get_u32(h, kKeyMask, &v) == ESP_OK && v != 0) {
            cfg_.mask = v;
        }
        if (nvs_get_u32(h, kKeyGw, &v) == ESP_OK) {
            cfg_.gw = v;
        }
        if (nvs_get_u32(h, kKeyDns, &v) == ESP_OK) {
            cfg_.dns = v;
        }
    }
    nvs_close(h);
}

bool EthLan8720::save(const Config &cfg) {
    nvs_handle_t h{};
    esp_err_t err = nvs_open(kNvsNs, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs open failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_blob(h, kKeyCfg, &cfg, sizeof(cfg));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs save failed: %s", esp_err_to_name(err));
        return false;
    }
    portENTER_CRITICAL(&live_mux_);
    cfg_ = cfg;
    portEXIT_CRITICAL(&live_mux_);
    return true;
}

bool EthLan8720::change_live(const Config &cfg) {
    portENTER_CRITICAL(&live_mux_);
    const Config previous_live = live_cfg_;
    portEXIT_CRITICAL(&live_mux_);
    if (!apply_now(cfg)) {
        return false;
    }
    if (!save(cfg)) {
        if (!apply_now(previous_live)) {
            ESP_LOGE(TAG, "restoring live IP after NVS failure failed");
        }
        return false;
    }
    return true;
}

bool EthLan8720::set_ip(uint32_t addr) {
    const ConfigWrite write(cfg_busy_);
    if (!write.acquired() || otaIsBusy() || addr == 0 || addr == 0xFFFFFFFFu) {
        return false;
    }
    Config next = cfg_;
    next.ip = addr;
    return change_live(next);
}

bool EthLan8720::set_mask(uint32_t mask) {
    const ConfigWrite write(cfg_busy_);
    if (!write.acquired() || otaIsBusy() || !setup_api::isContiguousSubnetMask(mask)) {
        return false;
    }
    Config next = cfg_;
    next.mask = mask;
    return change_live(next);
}

bool EthLan8720::set_gw(uint32_t gw) {
    const ConfigWrite write(cfg_busy_);
    if (!write.acquired() || otaIsBusy() || !setup_api::isSubnetGateway(cfg_.ip, cfg_.mask, gw)) {
        return false;
    }
    Config next = cfg_;
    next.gw = gw;
    next.dns = gw;
    return change_live(next);
}

EthLan8720::ConfigureResult EthLan8720::configure(uint32_t ip, uint32_t mask, uint32_t gw,
                                                 uint32_t &saved_gateway) {
    if (!setup_api::isInterfaceAddress(ip, mask)) {
        return ConfigureResult::Invalid;
    }
    const ConfigWrite write(cfg_busy_);
    if (!write.acquired()) {
        return ConfigureResult::Busy;
    }
    const Config next{ip, mask, gw != 0 ? gw : cfg_.gw, gw != 0 ? gw : cfg_.dns};
    if (!setup_api::isSubnetGateway(ip, mask, next.gw)) {
        return ConfigureResult::Invalid;
    }
    if (!save(next)) {
        return ConfigureResult::StorageFailed;
    }
    saved_gateway = next.gw;
    return ConfigureResult::Applied;
}

void EthLan8720::print() const {
    Config cfg{};
    portENTER_CRITICAL(&live_mux_);
    cfg = cfg_;
    portEXIT_CRITICAL(&live_mux_);
    Live live{};
    copyLive(live);
    char ip[16] = {};
    char mask[16] = {};
    char gw[16] = {};
    fmt_ip4(ip, sizeof(ip), cfg.ip);
    fmt_ip4(mask, sizeof(mask), cfg.mask);
    fmt_ip4(gw, sizeof(gw), cfg.gw);
    printf("ip=%s mask=%s gw=%s live=%s\n", ip, mask, gw, live.address);
}

void EthLan8720::ip_text(char *buf, size_t len) const {
    Live live;
    copyLive(live);
    snprintf(buf, len, "%s", live.address);
}

void EthLan8720::mask_text(char *buf, size_t len) const {
    Live live;
    copyLive(live);
    snprintf(buf, len, "%s", live.mask);
}

void EthLan8720::gw_text(char *buf, size_t len) const {
    Live live;
    copyLive(live);
    snprintf(buf, len, "%s", live.gateway);
}

void EthLan8720::mac_text(char *buf, size_t len) const {
    Live live;
    copyLive(live);
    snprintf(buf, len, "%s", live.mac);
}

bool EthLan8720::link_up() const {
    portENTER_CRITICAL(&live_mux_);
    const bool link = link_up_;
    portEXIT_CRITICAL(&live_mux_);
    return link;
}

bool EthLan8720::has_ip() const {
    portENTER_CRITICAL(&live_mux_);
    const bool got_ip = got_ip_;
    portEXIT_CRITICAL(&live_mux_);
    return got_ip;
}

void EthLan8720::reset() {
    if (!handle_) {
        return;
    }
    ESP_LOGW(TAG, "PHY power cycle");
    portENTER_CRITICAL(&live_mux_);
    link_up_ = false;
    got_ip_ = false;
    portEXIT_CRITICAL(&live_mux_);
    if (http_) {
        http_->stop();
    }
    (void)esp_eth_stop(handle_);
    phy_power(false);
    vTaskDelay(pdMS_TO_TICKS(100));
    phy_power(true);
    vTaskDelay(pdMS_TO_TICKS(200));
    if (esp_eth_start(handle_) != ESP_OK) {
        ESP_LOGE(TAG, "esp_eth_start after reset failed");
    }
}

void EthLan8720::on_eth_event(int32_t event_id, void *event_data) {
    switch (event_id) {
        case ETHERNET_EVENT_CONNECTED: {
            auto handle = *static_cast<esp_eth_handle_t *>(event_data);
            uint8_t mac[6] = {};
            (void)esp_eth_ioctl(handle, ETH_CMD_G_MAC_ADDR, mac);
            portENTER_CRITICAL(&live_mux_);
            link_up_ = true;
            memcpy(mac_, mac, sizeof(mac_));
            portEXIT_CRITICAL(&live_mux_);
            ESP_LOGI(TAG, "ETH link up, MAC %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2],
                     mac[3], mac[4], mac[5]);
            break;
        }
        case ETHERNET_EVENT_DISCONNECTED:
            portENTER_CRITICAL(&live_mux_);
            link_up_ = false;
            got_ip_ = false;
            portEXIT_CRITICAL(&live_mux_);
            if (http_) {
                http_->stop();
            }
            ESP_LOGI(TAG, "ETH link down");
            break;
        default:
            break;
    }
}

void EthLan8720::on_got_ip(const ip_event_got_ip_t *event) {
    if (event == nullptr || event->esp_netif != netif_) {
        return;
    }
    portENTER_CRITICAL(&live_mux_);
    got_ip_ = link_up_;
    const bool active = got_ip_;
    esp_ip4_addr_t ip{};
    ip.addr = live_cfg_.ip;
    portEXIT_CRITICAL(&live_mux_);
    if (active) {
        ESP_LOGI(TAG, "IP " IPSTR, IP2STR(&ip));
        if (http_) {
            http_->start();
        }
    }
}

void EthLan8720::eth_event(void *arg, esp_event_base_t, int32_t id, void *data) {
    static_cast<EthLan8720 *>(arg)->on_eth_event(id, data);
}

void EthLan8720::got_ip_event(void *arg, esp_event_base_t, int32_t, void *data) {
    static_cast<EthLan8720 *>(arg)->on_got_ip(static_cast<ip_event_got_ip_t *>(data));
}

void EthLan8720::begin(HttpStatus *http) {
    http_ = http;
    cfg_ = {ETH_TO_IP4(ETH01_IP4_ADDR), ETH_TO_IP4(ETH01_MASK_ADDR),
            ETH_TO_IP4(ETH01_GW4_ADDR), ETH_TO_IP4(ETH01_DNS4_ADDR)};
    load();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    gpio_config_t pwr = {};
    pwr.pin_bit_mask = 1ULL << PIN_ETH_PHY_POWER;
    pwr.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&pwr));
    phy_power(false);
    vTaskDelay(pdMS_TO_TICKS(100));
    phy_power(true);
    vTaskDelay(pdMS_TO_TICKS(200));

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    netif_ = esp_netif_new(&netif_cfg);
    ESP_ERROR_CHECK(esp_netif_set_hostname(netif_, "esp32-eth01"));
    if (!apply_static_ip(cfg_)) {
        ESP_LOGE(TAG, "static IP failed");
        return;
    }

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = ETH_PHY_ADDR;
    phy_config.reset_gpio_num = -1;

    eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac_config.smi_gpio.mdc_num = PIN_ETH_MDC;
    emac_config.smi_gpio.mdio_num = PIN_ETH_MDIO;
    emac_config.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac_config.clock_config.rmii.clock_gpio = EMAC_CLK_IN_GPIO;

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);
    esp_eth_phy_t *phy = esp_eth_phy_new_lan87xx(&phy_config);
    if (!mac || !phy) {
        ESP_LOGE(TAG, "LAN8720 MAC/PHY create failed");
        return;
    }

    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &handle_));

    uint8_t mac_bytes[6] = {};
    ESP_ERROR_CHECK(esp_read_mac(mac_bytes, ESP_MAC_ETH));
    ESP_ERROR_CHECK(esp_eth_ioctl(handle_, ETH_CMD_S_MAC_ADDR, mac_bytes));
    portENTER_CRITICAL(&live_mux_);
    memcpy(mac_, mac_bytes, sizeof(mac_));
    portEXIT_CRITICAL(&live_mux_);
    ESP_ERROR_CHECK(esp_netif_attach(netif_, esp_eth_new_netif_glue(handle_)));
    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &eth_event, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &got_ip_event, this));
    ESP_ERROR_CHECK(esp_eth_start(handle_));
}
