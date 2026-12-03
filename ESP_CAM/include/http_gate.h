#pragma once

#include "devices/device_caps.hpp"
#include "http_auth.h"
#include "http_cap.hpp"
#include "esp_http_server.h"

/**
 * Общие проверки доступа. Особые сочетания capability (вид aim, camera_link,
 * левая и правая клавиши меню) остаются в обработчике операции.
 * sessionActive() здесь не используется.
 */
enum class Caller { None, Operator, Service };

enum class RawAccess { Disabled, Operator, All };

/** Общая операция. Заголовок Authorization, даже неверный, отсекает cookie. Idle не двигает. */
Caller http_caller(httpd_req_t *req);
/**
 * Зонд сессии. Cookie важнее Bearer. Неверный Bearer при живой cookie — оператор.
 * Idle не сдвигается.
 */
Caller http_presented(httpd_req_t *req);
/** Операторская операция. Authorization не смотрится. Idle не двигает. */
bool http_operator(httpd_req_t *req);
/**
 * Продлить idle той operator session, чья cookie всё ещё на этом запросе.
 * Вызывать только после успешного результата operator-операции.
 * ESP_OK отправки 401, 403 или 500 таким результатом не является.
 * Service, probe и неуспех сюда не попадают. Новая сессия с другой cookie не продлевается.
 */
void http_slide_operator(httpd_req_t *req);
bool http_ui_client(httpd_req_t *req);

/**
 * Идентичность вызывающего до первого чанка/тела ответа.
 * После httpd_resp_send(_chunk) заголовки запроса в esp_http_server недоступны.
 */
struct HttpCallerPin {
    Caller caller{Caller::None};
    char secret[HttpAuth::kTokenLen + 1]{};
};

bool http_pin_caller(httpd_req_t *req, Caller caller, HttpCallerPin *pin);
bool http_caller_pinned(httpd_req_t *req, const HttpCallerPin *pin);
void http_caller_pin_wipe(HttpCallerPin *pin);

bool http_ota_busy();

/** RAM, по умолчанию Operator; PUT сохраняет в NVS (ph350/raw_access). */
RawAccess http_raw_access();
void http_set_raw_access(RawAccess access);
void http_load_raw_access();
void http_persist_raw_access(RawAccess access);
bool http_raw_allowed(Caller caller);
