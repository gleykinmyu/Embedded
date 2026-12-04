#pragma once

#include <cstddef>

#include "cJSON.h"

/**
 * Чистые помощники разбора JSON нового API. Без заголовков ESP:
 * хост-тесты собирают http_json.cpp вместе с cJSON.
 */

/**
 * Тело — ровно один JSON-объект. Хвост после значения (кроме пробелов), сырой NUL,
 * \\u0000, не объект и повтор ключа на любой глубине — отказ.
 * true — *out владеет деревом (cJSON_Delete). false — *out == nullptr, err получает причину:
 * "invalid json", "json object required" или "duplicate key".
 */
bool http_parse_object(const char *buf, size_t n, cJSON **out, char *err, size_t err_cap);

/** true, если есть поле вне списка или одно имя встретилось дважды. keys кончается nullptr. */
bool http_reject_unknown(const cJSON *obj, const char *const *keys);

/**
 * Поле нужного типа. JSON null не подходит ни под какой тип.
 * cJSON_True и cJSON_False оба принимаются как логическое значение.
 */
cJSON *http_require(const cJSON *obj, const char *key, int cjson_type);

/**
 * Целое значение JSON-числа в пределах int. 1.5 и значения вне int отвергаются;
 * 1e2 и 100.0 — целые и принимаются (JSON Schema integer).
 */
bool http_json_int(const cJSON *item, int *out);


/** Общий JSON ошибки. Невалидный объект details не добавляется. */
bool http_render_error(const char *code, const char *message, const char *details_json,
                       char *out, size_t cap);
