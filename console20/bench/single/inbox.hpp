#pragma once
#include <boot/file_update.hpp>
#include <boot/single_slot.hpp>
#include <mbedtls/sha256.h>
extern "C" {
const uint8_t* sector(unsigned);
extern volatile bool frozen, dirty;
}
namespace inbox {
constexpr unsigned sourceId = 4;
struct Cursor {
    const uint8_t* chain{};
    unsigned offset{};
    io::ConstBytes take(size_t limit) {
        auto pos = offset % 512;
        auto n = std::min<size_t>(limit, 512 - pos);
        auto p = sector(chain[offset / 512] + 5) + pos;
        offset += n;
        return {p, n};
    }
};
inline unsigned le16(const uint8_t* p) {
    return p[0] + 256u * p[1];
}
template<class Manager>
bool install(Manager& manager) {
    auto b = sector(0);
    if (le16(b + 11) != 512 || b[13] != 1 || le16(b + 14) != 1 || b[16] != 2 ||
        le16(b + 17) != 64 || le16(b + 19) != 192 || le16(b + 22) != 1 || le16(b + 510) != 0xaa55)
        return false;
    auto fat = sector(1);
    if (memcmp(fat, sector(2), 512))
        return false;
    const uint8_t* file = nullptr;
    for (unsigned i = 0; i < 64; i++) {
        auto e = sector(3 + i / 16) + 32 * (i % 16);
        if (!e[0])
            break;
        if ((e[11] & 0x18) || memcmp(e, "UPDATE  BIN", 11))
            continue;
        if (file)
            return false;
        file = e;
    }
    if (!file)
        return false;
    auto length = boot::word({file, 32}, 28);
    if (length < 124 || length > 185 * 512)
        return false;
    uint8_t chain[185];
    bool seen[187]{};
    auto c = le16(file + 26);
    for (unsigned i = 0; i < (length + 511) / 512; i++) {
        if (c < 2 || c > 186 || seen[c] || !sector(c + 5))
            return false;
        seen[c] = true;
        chain[i] = c;
        c = (le16(fat + c + c / 2) >> ((c & 1) * 4)) & 4095;
    }
    if (c < 4088)
        return false;
    Cursor source{chain};
    auto header = source.take(116);
    if (boot::word(header, 12) != length - 116)
        return false;
    // Verify the frozen payload before SingleSlot authorizes any erase.
    auto scan = source;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int err = mbedtls_sha256_starts_ret(&ctx, 0);
    while (!err && scan.offset < length) {
        auto b = scan.take(length - scan.offset);
        err = mbedtls_sha256_update_ret(&ctx, b.data(), b.size());
    }
    uint8_t digest[32];
    if (!err)
        err = mbedtls_sha256_finish_ret(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    if (err || memcmp(header.data() + 20, digest, 32))
        return false;
    boot::FileUpdate<Manager, Cursor> transfer(manager, sourceId);
    if (transfer.begin(source, length - 116, header) != io::Status::Ok)
        return false;
    auto s = transfer.step(2048);
    return s == io::Status::Ok;
}
}
