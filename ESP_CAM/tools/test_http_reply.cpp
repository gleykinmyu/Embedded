#include "http_reply.h"

#include "cJSON.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status)
{
    req->status = status;
    return ESP_OK;
}

esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type)
{
    req->type = type;
    return ESP_OK;
}

esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *name, const char *value)
{
    if (std::strcmp(name, "Cache-Control") != 0) {
        return ESP_FAIL;
    }
    req->cache_control = value;
    return ESP_OK;
}

esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, int length)
{
    ++req->sent;
    req->body.assign(body, length == HTTPD_RESP_USE_STRLEN ? std::strlen(body) : static_cast<size_t>(length));
    return ESP_OK;
}

esp_err_t http_frame_status(httpd_req_t *req) { return req->frame_status; }

namespace {

bool check(const httpd_req_t &reply, int status, const char *code, const char *message = nullptr,
           const char *sample = nullptr, const char *details = nullptr)
{
    cJSON *root = cJSON_Parse(reply.body.c_str());
    const cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
    const cJSON *actual_code = cJSON_GetObjectItemCaseSensitive(error, "code");
    const cJSON *actual_msg = cJSON_GetObjectItemCaseSensitive(error, "message");
    const cJSON *actual_details = cJSON_GetObjectItemCaseSensitive(error, "details");
    cJSON *expected_details = details ? cJSON_Parse(details) : nullptr;
    bool ok = reply.sent == 1 && reply.status.rfind(std::to_string(status) + " ", 0) == 0 &&
              reply.type == "application/json" && reply.cache_control == "no-store" &&
              cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "ok")) &&
              cJSON_IsString(actual_code) && std::strcmp(actual_code->valuestring, code) == 0 &&
              cJSON_IsString(actual_msg) && actual_msg->valuestring[0] != '\0' &&
              (!message || std::strcmp(actual_msg->valuestring, message) == 0) &&
              (details ? cJSON_Compare(actual_details, expected_details, true) : !actual_details);
    cJSON_Delete(expected_details);
    cJSON_Delete(root);
    if (ok && sample) {
        std::ofstream out(std::filesystem::path("build/host/samples") / (std::string(sample) + ".json"),
                          std::ios::binary);
        out << reply.body;
        ok = out.good();
    }
    std::cout << (ok ? "PASS " : "FAIL ") << status << ' ' << code << '\n';
    return ok;
}

} // namespace

int main()
{
    std::filesystem::create_directories("build/host/samples");
    bool passed = true;
    const struct {
        HttpError error;
        int status;
        const char *code;
        const char *sample;
    } errors[] = {
        {HttpError::InvalidParameter, 400, "invalid_parameter", "setAim__400_reply"},
        {HttpError::Unauthorized, 401, "unauthorized", "getStatus__401_reply"},
        {HttpError::Forbidden, 403, "forbidden", "setAim__403_forbidden"},
        {HttpError::Unsupported, 403, "unsupported", "setAim__403_unsupported"},
        {HttpError::ProtocolDisabled, 403, "protocol_disabled", "sendCameraFrame__403_disabled"},
        {HttpError::NotFound, 404, "not_found", nullptr},
        {HttpError::DeviceRejected, 409, "device_rejected", "setAim__409_reply"},
        {HttpError::Buffer, 500, "buffer", "setAim__500_buffer"},
        {HttpError::Internal, 500, "internal", "getStatus__500_reply"},
        {HttpError::OtaBusy, 503, "ota_busy", "setAim__503_ota"},
        {HttpError::DeviceIo, 503, "device_io", "setAim__503_io"},
        {HttpError::CameraUnavailable, 503, "camera_unavailable", "readCameraValues__503_offline"},
        {HttpError::DeviceTimeout, 504, "device_timeout", "setAim__504_reply"},
    };
    const char message[] = "reply \"quoted\" \\ tab\t line\n control\x01";
    for (const auto &row : errors) {
        httpd_req_t req;
        const bool sent = http_send_error(&req, row.error, message) == ESP_OK;
        passed = check(req, row.status, row.code, message, row.sample) && sent && passed;
    }

    const char details[] = R"({"failed_axis":"tilt","applied_axes":["pan"]})";
    const struct {
        ccam::Status error;
        int status;
        const char *code;
    } failures[] = {
        {ccam::Status::Param, 409, "device_rejected"},
        {ccam::Status::Nack, 409, "device_rejected"},
        {ccam::Status::Buffer, 500, "buffer"},
        {ccam::Status::Io, 503, "device_io"},
        {ccam::Status::Timeout, 504, "device_timeout"},
        {ccam::Status::Ok, 500, "internal"},
    };
    for (const auto &row : failures) {
        httpd_req_t req;
        const bool sent = http_send_device_failure(&req, row.error, details) == ESP_OK;
        passed = check(req, row.status, row.code, nullptr, nullptr, details) && sent && passed;
    }

    httpd_req_t partial;
    const bool partial_sent = http_send_device_failure(&partial, ccam::Status::Timeout, details) == ESP_OK;
    passed = check(partial, 504, "device_timeout", nullptr, "move__504_partial", details) && partial_sent && passed;

    httpd_req_t no_route;
    const bool not_found = http_on_404(&no_route, 0) == ESP_OK;
    passed = check(no_route, 404, "not_found") && not_found && passed;
    httpd_req_t wrong_method;
    const bool method_not_allowed = http_on_405(&wrong_method, 0) == ESP_OK;
    passed = check(wrong_method, 405, "invalid_parameter", "method not allowed") && method_not_allowed && passed;
    httpd_req_t malformed_frame;
    malformed_frame.frame_status = ESP_ERR_NOT_SUPPORTED;
    const bool closed = http_on_405(&malformed_frame, 0) == ESP_FAIL;
    passed = check(malformed_frame, 400, "invalid_parameter", "unsupported transfer encoding") && closed && passed;
    return passed ? 0 : 1;
}
