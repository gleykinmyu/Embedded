#include "http_body.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_timer.h"

namespace {

constexpr int64_t kHttpBodyReadUs = 5000000;

void set_err(char *err, size_t cap, const char *text)
{
    if (!err || cap == 0) {
        return;
    }
    snprintf(err, cap, "%s", text ? text : "");
}

void clear_body(HttpBody *out)
{
    if (!out) {
        return;
    }
    cJSON_Delete(out->root);
    out->root = nullptr;
}

bool eq_identity(const char *s)
{
    const char id[] = "identity";
    for (size_t i = 0; id[i] != '\0'; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<unsigned char>(c - 'A' + 'a');
        }
        if (c != static_cast<unsigned char>(id[i])) {
            return false;
        }
    }
    return s[sizeof(id) - 1] == '\0';
}

} // namespace

esp_err_t http_frame_status(httpd_req_t *req)
{
    if (!req) {
        return ESP_ERR_INVALID_ARG;
    }
    char te[48] = {};
    const esp_err_t hdr = httpd_req_get_hdr_value_str(req, "Transfer-Encoding", te, sizeof(te));
    if (hdr == ESP_ERR_HTTPD_RESULT_TRUNC || (hdr == ESP_OK && !eq_identity(te))) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (req->content_len > kHttpBodyMax) {
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

esp_err_t http_read_object(httpd_req_t *req, HttpBody *out, char *err, size_t err_cap)
{
    if (!req || !out) {
        set_err(err, err_cap, "invalid parameter");
        return ESP_ERR_INVALID_ARG;
    }
    clear_body(out);

    const esp_err_t frame = http_frame_status(req);
    if (frame == ESP_ERR_INVALID_SIZE) {
        set_err(err, err_cap, "body too large");
        return frame;
    }
    if (frame == ESP_ERR_NOT_SUPPORTED) {
        set_err(err, err_cap, "unsupported transfer encoding");
        return frame;
    }
    if (frame != ESP_OK) {
        set_err(err, err_cap, "invalid parameter");
        return frame;
    }
    if (req->content_len == 0) {
        set_err(err, err_cap, "body required");
        return ESP_ERR_INVALID_STATE;
    }

    char *buf = static_cast<char *>(malloc(req->content_len + 1));
    if (!buf) {
        set_err(err, err_cap, "out of memory");
        return ESP_ERR_NO_MEM;
    }

    size_t got = 0;
    const int64_t deadline = esp_timer_get_time() + kHttpBodyReadUs;
    while (got < req->content_len) {
        if (esp_timer_get_time() >= deadline) {
            free(buf);
            set_err(err, err_cap, "body timeout");
            return ESP_FAIL;
        }
        const int n = httpd_req_recv(req, buf + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            free(buf);
            set_err(err, err_cap, "body truncated");
            return ESP_FAIL;
        }
        got += static_cast<size_t>(n);
    }
    buf[got] = '\0';

    cJSON *root = nullptr;
    const bool parsed = http_parse_object(buf, got, &root, err, err_cap);
    free(buf);
    if (!parsed) {
        return ESP_ERR_INVALID_STATE;
    }
    out->root = root;
    return ESP_OK;
}

void http_body_free(HttpBody *body)
{
    clear_body(body);
}
