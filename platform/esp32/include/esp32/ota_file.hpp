#pragma once
#include <io/bytes.hpp>
#include <mbedtls/sha256.h>
#include <cstring>
namespace esp32 {
// Check payload completeness before handing a frozen file to EspOtaAB.
// The backend independently authenticates all 104 bytes and verifies flash.
template<class Cursor>
bool completeOtaFile(Cursor src,io::ConstBytes metadata){
    if(metadata.size()!=104 || !src.remaining)return false;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok=!mbedtls_sha256_starts(&ctx,0);
    while(ok && src.remaining){
        auto part=src.take(512);
        ok=!part.empty() && !mbedtls_sha256_update(&ctx,part.data(),part.size());
    }
    uint8_t digest[32];
    ok=ok && !mbedtls_sha256_finish(&ctx,digest) && !std::memcmp(digest,metadata.data()+8,32);
    mbedtls_sha256_free(&ctx);
    return ok;
}
}
