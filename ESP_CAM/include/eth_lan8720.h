#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "esp_eth.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

class HttpStatus;

class EthLan8720 {
public:
    void begin(HttpStatus *http);
    void reset();
    void ip_text(char *buf, size_t len) const;
    void mask_text(char *buf, size_t len) const;
    void gw_text(char *buf, size_t len) const;
    void mac_text(char *buf, size_t len) const;
    bool set_ip(uint32_t addr);
    bool set_mask(uint32_t mask);
    bool set_gw(uint32_t gw);
    enum class ConfigureResult { Applied, Invalid, StorageFailed, Busy };
    /** Только сохранение. Шлюз 0 сохраняет прежний, если он подходит новой подсети. */
    ConfigureResult configure(uint32_t ip, uint32_t mask, uint32_t gw, uint32_t &saved_gateway);
    void print() const;
    bool link_up() const;
    bool has_ip() const;

    /** Адрес, маска, шлюз, MAC и линк одной копией. Без NVS и без драйвера. */
    struct Live {
        bool link{false};
        char address[16]{"0.0.0.0"};
        char mask[16]{"0.0.0.0"};
        char gateway[16]{"0.0.0.0"};
        char mac[18]{"00:00:00:00:00:00"};
    };
    void copyLive(Live &out) const;

private:
    struct Config {
        uint32_t ip;
        uint32_t mask;
        uint32_t gw;
        uint32_t dns;
    };
    bool apply_static_ip(const Config &cfg);
    bool apply_now(const Config &cfg);
    void load();
    bool save(const Config &cfg);
    bool change_live(const Config &cfg);
    void phy_power(bool on);
    void on_eth_event(int32_t event_id, void *event_data);
    void on_got_ip(const ip_event_got_ip_t *event);

    static void eth_event(void *arg, esp_event_base_t base, int32_t id, void *data);
    static void got_ip_event(void *arg, esp_event_base_t base, int32_t id, void *data);

    HttpStatus *http_{};
    esp_netif_t *netif_{};
    esp_eth_handle_t handle_{};
    Config cfg_{};
    std::atomic_flag cfg_busy_ = ATOMIC_FLAG_INIT;
    Config live_cfg_{};
    uint8_t mac_[6]{};
    bool link_up_{};
    bool got_ip_{};
    mutable portMUX_TYPE live_mux_ = portMUX_INITIALIZER_UNLOCKED;
};
