#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

/**
 * REST: движение. Каждый обработчик сам проверяет доступ (operator или service),
 * тело и допуск движения; ответ уходит после отпускания DeviceLock.
 *   POST /api/motion         http_motion_move
 *   POST /api/motion/stop    http_motion_stop
 *   POST /api/motion/home    http_motion_home
 *   PUT  /api/motion/rate    http_motion_rate
 */
esp_err_t http_motion_move(httpd_req_t *req);
esp_err_t http_motion_stop(httpd_req_t *req);
esp_err_t http_motion_home(httpd_req_t *req);
esp_err_t http_motion_rate(httpd_req_t *req);
