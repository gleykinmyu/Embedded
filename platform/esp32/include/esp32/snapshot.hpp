#pragma once
#include <io/bytes.hpp>
#include <esp_ota_ops.h>
#include <esp_image_format.h>
#include <esp_heap_caps.h>
#include <miniz.h>
#include <algorithm>

namespace esp32 {
// Read-only mapping of the running image, retained until reboot. No slot padding.
inline io::ConstBytes runningImage(){
    static const auto view=[]()->io::ConstBytes{
        const auto* app=esp_ota_get_running_partition();
        if(!app)return {};
        esp_partition_pos_t pos{app->address,app->size};
        static esp_image_metadata_t meta{};
        if(esp_image_get_metadata(&pos,&meta)!=ESP_OK ||
           !meta.image_len || meta.image_len>app->size)return {};
        esp_partition_mmap_handle_t handle;
        const void* bytes=nullptr;
        if(esp_partition_mmap(app,0,meta.image_len,ESP_PARTITION_MMAP_DATA,&bytes,&handle)!=ESP_OK)return {};
        return {static_cast<const uint8_t*>(bytes),meta.image_len};
    }();
    return view;
}
// The caller owns the returned PSRAM allocation until heap_caps_free().
inline io::ConstBytes inflateSnapshot(io::ConstBytes packed,size_t maximum){
    if(!maximum || maximum>0x40000000u)return {};
    constexpr unsigned caps=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    auto decoder=static_cast<tinfl_decompressor*>(heap_caps_malloc(sizeof(tinfl_decompressor),caps));
    if(!decoder)return {};
    io::ConstBytes result;
    for(size_t capacity=std::min<size_t>(4096,maximum);;capacity=std::min(capacity*2,maximum)){
        auto out=static_cast<uint8_t*>(heap_caps_malloc(capacity,caps));
        if(!out)break;
        tinfl_init(decoder);
        size_t n=capacity,in=packed.size();
        auto rc=tinfl_decompress(decoder,packed.data(),&in,out,out,&n,
            TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        if(rc==TINFL_STATUS_DONE && in==packed.size() && n && n<=maximum){
            result={out,n};
            break;
        }
        heap_caps_free(out);
        if(capacity==maximum || rc!=TINFL_STATUS_HAS_MORE_OUTPUT)break;
    }
    heap_caps_free(decoder);
    return result;
}
} // namespace esp32
