#pragma once

#include "esp_http_server.h"
#include "protocol/pt_types.hpp"

esp_err_t http_post_power(httpd_req_t *req);

esp_err_t http_post_limit_toggle(httpd_req_t *req, ccam::LimitAxis axis);
esp_err_t http_put_limit(httpd_req_t *req, ccam::LimitAxis axis);

esp_err_t http_patch_installation_axes(httpd_req_t *req);
esp_err_t http_put_installation_tilt_span(httpd_req_t *req);

esp_err_t http_put_tally(httpd_req_t *req);
esp_err_t http_put_wireless_control(httpd_req_t *req);
esp_err_t http_put_washer(httpd_req_t *req);
esp_err_t http_put_option_output(httpd_req_t *req);
esp_err_t http_put_wiper(httpd_req_t *req);
esp_err_t http_put_fan(httpd_req_t *req, bool secondary);

esp_err_t http_put_bridge_models(httpd_req_t *req);
esp_err_t http_put_network(httpd_req_t *req);