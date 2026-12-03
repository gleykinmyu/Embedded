#pragma once

#include "esp_http_server.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_auth.h"

class EthLan8720;
class Ph350Ctrl;

class HttpStatus {
public:
    HttpStatus(EthLan8720 &eth, Ph350Ctrl &pt);
    void start();
    void stop();
    bool listening() const { return srv_ != nullptr; }
    HttpAuth &auth() { return auth_; }
    const HttpAuth &auth() const { return auth_; }
    bool resetPassword() { return auth_.resetPassword(); }
    TaskHandle_t sessionWatchTaskHandle() const { return sess_wd_task_; }
    EthLan8720 &eth() { return eth_; }
    Ph350Ctrl &pt() { return pt_; }

    /**
     * Один проход конца operator-сессии. Вызывающий уже держит DeviceLock.
     * req == nullptr — CLI. Mutex HttpAuth не удерживается во время STOP.
     */
    MotionGate admitMotion(httpd_req_t *req, ccam::Status *stop_status);

private:
    esp_err_t on_root(httpd_req_t *req);

    /** Обрыв cookie-сессии → стоп pan/tilt/zoom/focus (браузер мог держать стрелку). */
    static void sessionWatchTask(void *arg);

    static HttpStatus &self(httpd_req_t *req);
    static esp_err_t root_get(httpd_req_t *req);

    EthLan8720 &eth_;
    Ph350Ctrl &pt_;
    HttpAuth auth_{};
    httpd_handle_t srv_{};
    SemaphoreHandle_t mu_{};
    TaskHandle_t sess_wd_task_{nullptr};
};