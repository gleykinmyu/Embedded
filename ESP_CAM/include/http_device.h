#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include "http_body.h"
#include "http_gate.h"

class HttpStatus;
class Ph350Ctrl;

/**
 * Общий шаблон REST-операции устройства. Образец: src/http_motion.cpp.
 *
 *   1. http_require_caller   operator или service, иначе 401.
 *   2. http_require_body    весь разбор и проверка тела, DeviceLock не нужен. Операции без тела
 *                           этот шаг пропускают.
 *   3. http_require_*_cap   capability: 403 unsupported с details.capability, шина не трогается.
 *   4. Ph350Ctrl::DeviceLock допуск (HttpStatus::admitMotion для движения), операция,
 *                           копия результата в локальную структуру. Под замком нет
 *                           ответа, malloc, printf и пауз (tools/test_lock_scope.py).
 *   5. после замка          http_finish_ok или http_send_*: сериализация и отправка.
 *
 * Помощники возвращают true, когда можно идти дальше. false — ответ уже отправлен;
 * *sent хранит результат отправки, его и возвращает обработчик (ESP_OK у отправленной
 * ошибки — норма, а не сигнал продолжать).
 */

HttpStatus *http_owner(httpd_req_t *req);
Ph350Ctrl *http_ctrl(httpd_req_t *req);

/** operator (cookie) или service (Bearer) по правилам http_caller. Иначе 401. */
bool http_require_caller(httpd_req_t *req, Caller *caller, esp_err_t *sent);

/**
 * Тело — JSON-объект. Нет тела, битый JSON, повтор ключа — 400 invalid_parameter;
 * нехватка памяти — 500 buffer; обрыв — ESP_FAIL (сокет закрывать).
 * true — body->root владеет объектом, вызывающий снимает http_body_free.
 */
bool http_require_body(httpd_req_t *req, HttpBody *body, esp_err_t *sent);

/** Флаг головы/камеры false → 403 unsupported, details.capability = capability_key. */
bool http_send_unsupported(httpd_req_t *req, const char *capability_key, esp_err_t *sent);
bool http_require_head_cap(httpd_req_t *req, Cap cap, const char *capability_key, esp_err_t *sent);
bool http_require_cam_cap(httpd_req_t *req, Cap cap, const char *capability_key, esp_err_t *sent);

/** Успех: продлить idle только для operator, затем 200 {"ok":true,"data":data_json}. */
esp_err_t http_finish_ok(httpd_req_t *req, Caller caller, const char *data_json);

/** Check immediately before a bus operation, under DeviceLock. */
MotionGate http_bus_admit(httpd_req_t *req, Caller caller);
/** Map a failed bus admission after releasing DeviceLock. */
bool http_bus_ok(httpd_req_t *req, MotionGate gate, esp_err_t *sent);
