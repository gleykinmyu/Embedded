#pragma once

#include "esp_err.h"

#include <cstddef>
#include <string>

struct httpd_req_t {
    std::string status;
    std::string type;
    std::string cache_control;
    std::string body;
    unsigned sent = 0;
    esp_err_t frame_status = ESP_OK;
};

using httpd_err_code_t = int;
constexpr int HTTPD_RESP_USE_STRLEN = -1;

esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *name, const char *value);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, int length);
