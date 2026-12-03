#pragma once

#include "esp_http_server.h"

esp_err_t http_get_aim(httpd_req_t *req);
esp_err_t http_put_aim(httpd_req_t *req);
esp_err_t http_get_optics(httpd_req_t *req);
esp_err_t http_patch_optics(httpd_req_t *req);
esp_err_t http_put_optics_position_control(httpd_req_t *req);
esp_err_t http_get_presets(httpd_req_t *req);
esp_err_t http_get_presets_latest(httpd_req_t *req);
esp_err_t http_put_preset_store(httpd_req_t *req, uint8_t preset);
esp_err_t http_delete_preset(httpd_req_t *req, uint8_t preset);
esp_err_t http_post_preset_recall(httpd_req_t *req, uint8_t preset);
esp_err_t http_put_preset_travel_path(httpd_req_t *req);
esp_err_t http_put_preset_travel_speed(httpd_req_t *req);
esp_err_t http_put_preset_travel_table(httpd_req_t *req);