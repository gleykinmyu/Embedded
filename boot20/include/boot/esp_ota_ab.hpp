#pragma once
#include "update.hpp"
#include "esp_ota_ops.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ecdsa.h"
#include <cstring>

#if !defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) || !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "EspOtaAB requires ESP-IDF bootloader rollback"
#endif

namespace boot {
// Begin: 4-byte family, LE32 hardware profile, SHA256(image), raw P256 r||s.
// The signature covers SHA256(first 40 metadata bytes || LE32 image length).
class EspOtaAB final : public IFirmwareUpdate {
    uint32_t family_, profile_, capacity_;
    const uint8_t* key_; // uncompressed SEC1 point, borrowed for the backend lifetime
    const esp_partition_t* dest_{};
    esp_ota_handle_t handle_{};
    uint32_t size_{}, used_{};
    uint8_t digest_[32]{};
    bool writing_{}, verified_{};

    bool authorized(ImageInfo image) const noexcept {
        auto m = image.metadata;
        if (m.size() != 104 || std::memcmp(m.data(), &family_, 4) ||
            std::memcmp(m.data() + 4, &profile_, 4))
            return false;
        uint8_t msg[44], hash[32];
        std::memcpy(msg, m.data(), 40);
        std::memcpy(msg + 40, &image.size, 4);
        if (mbedtls_sha256(msg, sizeof(msg), hash, 0))
            return false;
        mbedtls_ecp_group g;
        mbedtls_ecp_point q;
        mbedtls_mpi r, s;
        mbedtls_ecp_group_init(&g);
        mbedtls_ecp_point_init(&q);
        mbedtls_mpi_init(&r);
        mbedtls_mpi_init(&s);
        bool ok = !mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) &&
                  !mbedtls_ecp_point_read_binary(&g, &q, key_, 65) &&
                  !mbedtls_ecp_check_pubkey(&g, &q) &&
                  !mbedtls_mpi_read_binary(&r, m.data() + 40, 32) &&
                  !mbedtls_mpi_read_binary(&s, m.data() + 72, 32) &&
                  !mbedtls_ecdsa_verify(&g, hash, 32, &q, &r, &s);
        mbedtls_mpi_free(&r);
        mbedtls_mpi_free(&s);
        mbedtls_ecp_point_free(&q);
        mbedtls_ecp_group_free(&g);
        return ok;
    }

public:
    EspOtaAB(uint32_t family, uint32_t profile, uint32_t capacity, const uint8_t (&key)[65])
        : family_(family), profile_(profile), capacity_(capacity), key_(key) {}
    EspOtaAB(const EspOtaAB&) = delete;
    EspOtaAB& operator=(const EspOtaAB&) = delete;
    ~EspOtaAB() override { abort(); }
    Capabilities capabilities() const noexcept override {
        return {capacity_, family_, true, true, false};
    }
    static bool pending() noexcept {
        esp_ota_img_states_t state;
        const auto* running = esp_ota_get_running_partition();
        if (running && running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY)
            return false;
        return !running || esp_ota_get_state_partition(running, &state) != ESP_OK ||
               state != ESP_OTA_IMG_VALID;
    }
    Status begin(ImageInfo image) noexcept override {
        if (writing_ || pending())
            return Status::NotReady;
        verified_ = false;
        if (!image.size || image.size > capacity_)
            return Status::OutOfRange;
        if (!authorized(image))
            return Status::AccessDenied;
        dest_ = esp_ota_get_next_update_partition(nullptr);
        if (!dest_ || dest_ == esp_ota_get_running_partition() || image.size > dest_->size)
            return Status::OutOfRange;
        if (esp_ota_begin(dest_, OTA_WITH_SEQUENTIAL_WRITES, &handle_) != ESP_OK)
            return Status::IoError;
        std::memcpy(digest_, image.metadata.data() + 8, 32);
        size_ = image.size;
        used_ = 0;
        writing_ = true;
        return Status::Ok;
    }
    Status write(uint32_t offset, io::ConstBytes data) noexcept override {
        if (!writing_ || data.empty() || offset != used_ || data.size() > size_ - used_)
            return Status::OutOfRange;
        if (esp_ota_write(handle_, data.data(), data.size()) != ESP_OK)
            return Status::IoError;
        used_ += data.size();
        return Status::Ok;
    }
    Status finish() noexcept override {
        if (!writing_ || used_ != size_)
            return Status::NotReady;
        writing_ = false;
        if (esp_ota_end(handle_) != ESP_OK)
            return Status::DataError;
        const void* ptr = nullptr;
        esp_partition_mmap_handle_t map;
        if (esp_partition_mmap(dest_, 0, size_, ESP_PARTITION_MMAP_DATA, &ptr, &map) != ESP_OK)
            return Status::IoError;
        uint8_t hash[32];
        verified_ = !mbedtls_sha256(static_cast<const uint8_t*>(ptr), size_, hash, 0) &&
                    !std::memcmp(hash, digest_, 32);
        esp_partition_munmap(map);
        return verified_ ? Status::Ok : Status::DataError;
    }
    Status activate() noexcept override {
        if (!verified_)
            return Status::NotReady;
        if (esp_ota_set_boot_partition(dest_) != ESP_OK)
            return Status::IoError;
        verified_ = false;
        return Status::Ok;
    }
    void abort() noexcept override {
        if (writing_)
            esp_ota_abort(handle_);
        writing_ = verified_ = false;
    }
    Status confirm() noexcept override {
        return !pending() || esp_ota_mark_app_valid_cancel_rollback() == ESP_OK ? Status::Ok
                                                                                : Status::IoError;
    }
};
}
