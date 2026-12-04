#include "http_json.h"

#include <cctype>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

void set_err(char *err, size_t cap, const char *text)
{
    if (!err || cap == 0) {
        return;
    }
    snprintf(err, cap, "%s", text ? text : "");
}

bool tail_only_space(const char *p, const char *end)
{
    for (; p < end; ++p) {
        if (!std::isspace(static_cast<unsigned char>(*p))) {
            return false;
        }
    }
    return true;
}

bool is_hex(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/** Сырой NUL или экранированный U+0000. \\u0000 внутри JSON-строки тоже отвергается. */
bool has_embedded_nul(const char *buf, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(buf[i]);
        if (c == '\0') {
            return true;
        }
        if (c != '\\' || i + 1 >= n) {
            continue;
        }
        const unsigned char e = static_cast<unsigned char>(buf[i + 1]);
        if (e == '"' || e == '\\' || e == '/' || e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't') {
            ++i;
            continue;
        }
        if (e != 'u' || i + 5 >= n) {
            continue;
        }
        bool hex = true;
        bool zeros = true;
        for (size_t k = 0; k < 4; ++k) {
            const unsigned char h = static_cast<unsigned char>(buf[i + 2 + k]);
            if (!is_hex(h)) {
                hex = false;
                break;
            }
            if (h != '0') {
                zeros = false;
            }
        }
        if (hex && zeros) {
            return true;
        }
        if (hex) {
            i += 5;
        }
    }
    return false;
}

bool duplicate_keys(const cJSON *node)
{
    if (!node) {
        return false;
    }
    if (cJSON_IsArray(node)) {
        for (const cJSON *child = node->child; child; child = child->next) {
            if (duplicate_keys(child)) {
                return true;
            }
        }
        return false;
    }
    if (!cJSON_IsObject(node)) {
        return false;
    }
    for (const cJSON *item = node->child; item; item = item->next) {
        if (!item->string) {
            return true;
        }
        for (const cJSON *prev = node->child; prev != item; prev = prev->next) {
            if (prev->string && strcmp(prev->string, item->string) == 0) {
                return true;
            }
        }
        if (duplicate_keys(item)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool http_parse_object(const char *buf, size_t n, cJSON **out, char *err, size_t err_cap)
{
    if (out) {
        *out = nullptr;
    }
    if (!buf || !out) {
        set_err(err, err_cap, "invalid json");
        return false;
    }
    if (has_embedded_nul(buf, n)) {
        set_err(err, err_cap, "invalid json");
        return false;
    }

    const char *end = nullptr;
    cJSON *root = cJSON_ParseWithLengthOpts(buf, n, &end, 0);
    const bool junk = !root || !end || end < buf || end > buf + n || !tail_only_space(end, buf + n);
    if (junk) {
        cJSON_Delete(root);
        set_err(err, err_cap, "invalid json");
        return false;
    }
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        set_err(err, err_cap, "json object required");
        return false;
    }
    if (duplicate_keys(root)) {
        cJSON_Delete(root);
        set_err(err, err_cap, "duplicate key");
        return false;
    }
    *out = root;
    set_err(err, err_cap, "");
    return true;
}

bool http_reject_unknown(const cJSON *obj, const char *const *keys)
{
    if (!obj || !cJSON_IsObject(obj)) {
        return true;
    }
    for (const cJSON *item = obj->child; item; item = item->next) {
        if (!item->string) {
            return true;
        }
        int seen = 0;
        for (const cJSON *prev = obj->child; prev && prev != item; prev = prev->next) {
            if (prev->string && strcmp(prev->string, item->string) == 0) {
                ++seen;
            }
        }
        if (seen > 0) {
            return true;
        }
        bool known = false;
        if (keys) {
            for (const char *const *k = keys; *k; ++k) {
                if (strcmp(*k, item->string) == 0) {
                    known = true;
                    break;
                }
            }
        }
        if (!known) {
            return true;
        }
    }
    return false;
}

cJSON *http_require(const cJSON *obj, const char *key, int cjson_type)
{
    if (!obj || !key || !cJSON_IsObject(obj)) {
        return nullptr;
    }
    cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!item || cJSON_IsNull(item)) {
        return nullptr;
    }
    const int kind = item->type & 0xFF;
    if (cjson_type == cJSON_True || cjson_type == cJSON_False) {
        if (kind == cJSON_True || kind == cJSON_False) {
            return item;
        }
        return nullptr;
    }
    if (kind != cjson_type) {
        return nullptr;
    }
    return item;
}

bool http_json_int(const cJSON *item, int *out)
{
    if (!cJSON_IsNumber(item) || !out) {
        return false;
    }
    const double v = item->valuedouble;
    if (v < -2147483648.0 || v > 2147483647.0) {
        return false;
    }
    const int n = item->valueint;
    if (static_cast<double>(n) != v) {
        return false;
    }
    *out = n;
    return true;
}


bool http_render_error(const char *code, const char *message, const char *details_json,
                       char *out, size_t cap)
{
    if (!out || cap == 0 || cap > INT_MAX) {
        return false;
    }

    cJSON root{};
    root.type = cJSON_Object;
    cJSON ok{};
    ok.type = cJSON_False;
    ok.string = const_cast<char *>("ok");
    root.child = &ok;

    cJSON error{};
    error.type = cJSON_Object;
    error.string = const_cast<char *>("error");
    ok.next = &error;

    cJSON code_node{};
    code_node.type = cJSON_String;
    code_node.string = const_cast<char *>("code");
    code_node.valuestring = const_cast<char *>(code);
    error.child = &code_node;

    cJSON message_node{};
    message_node.type = cJSON_String;
    message_node.string = const_cast<char *>("message");
    message_node.valuestring = const_cast<char *>(message);
    code_node.next = &message_node;

    cJSON *details = nullptr;
    if (details_json && http_parse_object(details_json, std::strlen(details_json), &details,
                                          nullptr, 0)) {
        details->string = const_cast<char *>("details");
        details->type |= cJSON_StringIsConst;
        message_node.next = details;
    }

    const bool rendered = cJSON_PrintPreallocated(&root, out, static_cast<int>(cap), false);
    cJSON_Delete(details);
    return rendered;
}
