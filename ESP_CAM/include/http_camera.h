#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

/**
 * REST /api/camera/*. Шаблон: include/http_device.h. Камерные операции не двигают голову,
 * admitMotion не нужен. Порядок: caller, OTA, capability по x-capability, разбор тела
 * и каталога, transmitter камеры (503 camera_unavailable), DeviceLock, ответ после замка.
 */

esp_err_t http_camera_get_catalog(httpd_req_t *req);
/** Не конверт: application/x-ndjson, строки CameraValueLine. */
esp_err_t http_camera_get_values(httpd_req_t *req);
esp_err_t http_camera_get_model(httpd_req_t *req);
esp_err_t http_camera_get_version(httpd_req_t *req);
esp_err_t http_camera_get_osd_catalog(httpd_req_t *req);
esp_err_t http_camera_get_osd(httpd_req_t *req);
esp_err_t http_camera_put_osd(httpd_req_t *req);
esp_err_t http_camera_put_menu(httpd_req_t *req);
esp_err_t http_camera_post_menu_key(httpd_req_t *req);
/** Один обработчик на все PUT параметров: операция выбирается по хвосту пути. */
esp_err_t http_camera_write(httpd_req_t *req);
esp_err_t http_camera_sample_white(httpd_req_t *req);
esp_err_t http_camera_sample_black(httpd_req_t *req);
