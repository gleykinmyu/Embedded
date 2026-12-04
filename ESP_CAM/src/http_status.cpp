#include "http_status.h"

#include "http_api.h"
#include "http_gate.h"
#include "http_reply.h"

#include <stddef.h>

#include "device_guard.hpp"
#include "eth_lan8720.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ota_busy.h"
#include "ph350_ctrl.h"
#include "task_stacks.h"

static const char *TAG = "http";

// pio_idf_embed_txt(generated/status.html) — PIO-safe IDF embed
extern const char status_html_start[] asm("_binary_status_html_start");
extern const char status_html_end[] asm("_binary_status_html_end");

namespace {

struct HttpMu {
    SemaphoreHandle_t mu;
    explicit HttpMu(SemaphoreHandle_t m) : mu(m) {
        if (mu) {
            xSemaphoreTake(mu, portMAX_DELAY);
        }
    }
    ~HttpMu() {
        if (mu) {
            xSemaphoreGive(mu);
        }
    }
    HttpMu(const HttpMu &) = delete;
    HttpMu &operator=(const HttpMu &) = delete;
};

} // namespace

HttpStatus::HttpStatus(EthLan8720 &eth, Ph350Ctrl &pt) : eth_(eth), pt_(pt) {
    mu_ = xSemaphoreCreateMutex();
    // Hardware STOP retries must run even when auth cannot start.
    const bool auth_ready = auth_.begin();
    if (xTaskCreate(&HttpStatus::sessionWatchTask, "sess_wd", app_tasks::kSessWdStackWords, this, 6,
                    &sess_wd_task_) != pdPASS) {
        ESP_LOGE(TAG, "sess_wd task failed");
    } else if (auth_ready) {
        pt_.setSessionWatchReady();
    }
}

void HttpStatus::sessionWatchTask(void *arg)
{
    auto *self = static_cast<HttpStatus *>(arg);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        self->auth_.expireIdle();
        Ph350Ctrl::DeviceLock dev(self->pt_);
        if (otaIsBusy()) {
            /* Флаг конца сессии не снимать: STOP во время записи flash потеряется. */
            continue;
        }
        if (self->admitMotion(nullptr, nullptr) == MotionGate::StopFailed) {
            ESP_LOGW(TAG, "session end stop incomplete");
        }
        self->pt_.expireMotion();
    }
}

HttpStatus &HttpStatus::self(httpd_req_t *req) {
    return *static_cast<HttpStatus *>(req->user_ctx);
}

MotionGate HttpStatus::admitMotion(httpd_req_t *req, ccam::Status *stop_status)
{
    if (sess_wd_task_ == nullptr) {
        if (stop_status) {
            *stop_status = ccam::Status::Io;
        }
        return MotionGate::StopFailed;
    }
    /* DeviceLock уже удерживается. haltMotion берёт его повторно с этой задачи. */
    const MotionGateResult result = gateMotion(
        otaIsBusy(), pt_.globalStopOpen(), [&] { return auth_.takeSessionEnd(); },
        [&] { return pt_.haltMotion(); }, [&] { return auth_.sessionEndPending(); },
        [&] { return auth_.motionAdmit(req); });
    if (stop_status != nullptr) {
        *stop_status = result.stop_status;
    }
    return result.gate;
}

esp_err_t HttpStatus::on_root(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    // TEXT embed: null-terminated; end includes trailing NUL.
    const size_t len = static_cast<size_t>(status_html_end - status_html_start);
    const size_t send_len = (len > 0 && status_html_start[len - 1] == '\0') ? (len - 1) : len;
    return httpd_resp_send(req, status_html_start, send_len);
}

esp_err_t HttpStatus::root_get(httpd_req_t *req) {
    return self(req).on_root(req);
}

void HttpStatus::stop() {
    HttpMu guard(mu_);
    if (!srv_) {
        return;
    }
    httpd_stop(srv_);
    srv_ = nullptr;
}

void HttpStatus::start() {
    HttpMu guard(mu_);
    if (srv_ || !auth_.ready()) {
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 48;
    cfg.stack_size = 10240;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&srv_, &cfg) != ESP_OK) {
        srv_ = nullptr;
        ESP_LOGE(TAG, "httpd start failed");
        return;
    }
    http_load_raw_access();
    auto abort_http = [this]() {
        httpd_stop(srv_);
        srv_ = nullptr;
        ESP_LOGE(TAG, "HTTP start aborted");
    };
    httpd_uri_t root = {};
    root.uri = "/";
    root.method = HTTP_GET;
    root.handler = root_get;
    root.user_ctx = this;
    if (httpd_register_uri_handler(srv_, &root) != ESP_OK || !http_api_register(srv_, this) ||
        httpd_register_err_handler(srv_, HTTPD_404_NOT_FOUND, http_on_404) != ESP_OK ||
        httpd_register_err_handler(srv_, HTTPD_405_METHOD_NOT_ALLOWED, http_on_405) != ESP_OK) {
        abort_http();
        return;
    }
    ESP_LOGI(TAG, "HTTP listen :80");
}