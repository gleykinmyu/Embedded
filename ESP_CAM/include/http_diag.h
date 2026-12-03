#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t http_diag_get_exposure(httpd_req_t *req);
esp_err_t http_diag_get_fault(httpd_req_t *req);
esp_err_t http_diag_get_landing(httpd_req_t *req);
esp_err_t http_diag_get_head_version(httpd_req_t *req);
esp_err_t http_diag_get_heater(httpd_req_t *req);
esp_err_t http_diag_get_defroster(httpd_req_t *req);
esp_err_t http_diag_get_protocol_access(httpd_req_t *req);
esp_err_t http_diag_put_protocol_access(httpd_req_t *req);
esp_err_t http_diag_post_head_frame(httpd_req_t *req);
esp_err_t http_diag_post_camera_frame(httpd_req_t *req);