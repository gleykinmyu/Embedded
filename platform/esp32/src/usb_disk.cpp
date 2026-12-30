#include <esp32/usb_disk.hpp>
#include <esp_private/usb_phy.h>
#include <atomic>
#include <cstring>
#include "tusb.h"

namespace {
io::block::IBlockDevice* disk;
uint32_t sectors;
bool ejected;
esp32::UsbIdentity identity;
std::atomic<bool> sending{};
tusb_desc_device_t descriptor{};
constexpr uint8_t config[]={
    TUD_CONFIG_DESCRIPTOR(1,3,0,TUD_CONFIG_DESC_LEN+TUD_CDC_DESC_LEN+TUD_MSC_DESC_LEN,0,250),
    TUD_CDC_DESCRIPTOR(0,0,0x81,8,0x02,0x82,64),
    TUD_MSC_DESCRIPTOR(2,0,0x03,0x83,64)
};
void usbTask(void*){for(;;)tud_task();}
}
extern "C" {
const uint8_t* tud_descriptor_device_cb(){return reinterpret_cast<const uint8_t*>(&descriptor);}
const uint8_t* tud_descriptor_configuration_cb(uint8_t n){return n?nullptr:config;}
const uint16_t* tud_descriptor_string_cb(uint8_t n,uint16_t){
    static uint16_t text[32];
    const char* strings[]={nullptr,identity.manufacturer,identity.product,identity.serial};
    if(n>=4)return nullptr;
    unsigned count=1;
    if(!n)text[1]=0x0409;
    else{
        count=0;
        for(auto s=strings[n];*s && count<31;++s)text[++count]=uint8_t(*s);
    }
    text[0]=(TUSB_DESC_STRING<<8)|(2+2*count);
    return text;
}
void tud_msc_inquiry_cb(uint8_t,uint8_t* vendor,uint8_t* product,uint8_t* rev){
    std::memcpy(vendor,"Embedded",8);
    std::memcpy(product,"Read-only volume",16);
    std::memcpy(rev,"1.00",4);
}
bool tud_msc_test_unit_ready_cb(uint8_t lun){
    if(!lun && !ejected)return true;
    tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3a,0);
    return false;
}
bool tud_msc_start_stop_cb(uint8_t,uint8_t,bool start,bool load){
    if(load)ejected=!start;
    return true;
}
void tud_mount_cb(){ejected=false;sending=false;}
void tud_msc_capacity_cb(uint8_t,uint32_t* count,uint16_t* size){*count=sectors;*size=512;}
bool tud_msc_is_writable_cb(uint8_t){return false;}
int32_t tud_msc_write10_cb(uint8_t lun,uint32_t,uint32_t,uint8_t*,uint32_t){
    tud_msc_set_sense(lun,SCSI_SENSE_DATA_PROTECT,0x27,0);
    return -1;
}
int32_t tud_msc_read10_cb(uint8_t lun,uint32_t lba,uint32_t off,void* buf,uint32_t n){
    if(!tud_msc_test_unit_ready_cb(lun))return -1;
    if(lba>=sectors || off>=512 || n>512-off){
        tud_msc_set_sense(lun,SCSI_SENSE_ILLEGAL_REQUEST,0x21,0);
        return -1;
    }
    static uint8_t scratch[512];
    auto dst=n==512?static_cast<uint8_t*>(buf):scratch;
    if(disk->read(lba,{dst,512},0)!=io::Status::Ok){
        tud_msc_set_sense(lun,SCSI_SENSE_MEDIUM_ERROR,0x11,0);
        return -1;
    }
    if(n!=512)std::memcpy(buf,scratch+off,n);
    return n;
}
int32_t tud_msc_scsi_cb(uint8_t lun,const uint8_t* cmd,void*,uint16_t){
    if(cmd[0]==0x35)return 0; // SYNCHRONIZE CACHE
    tud_msc_set_sense(lun,SCSI_SENSE_ILLEGAL_REQUEST,0x20,0);
    return -1;
}
void tud_cdc_tx_complete_cb(uint8_t){
    if(tud_cdc_write_available()==CFG_TUD_CDC_TX_BUFSIZE)sending=false;
}
}
namespace esp32 {
bool startUsbDisk(io::block::IBlockDevice& dev,UsbIdentity id){
    auto layout=dev.layout();
    if(disk || dev.state()!=io::block::State::ReadOnly || layout.status!=io::Status::Ok ||
       layout.value.blockSize!=512 || !layout.value.blockCount ||
       !id.manufacturer || !id.product || !id.serial)return false;
    descriptor.bLength=sizeof(descriptor);
    descriptor.bDescriptorType=TUSB_DESC_DEVICE;
    descriptor.bcdUSB=0x0200;
    descriptor.bDeviceClass=0xef;
    descriptor.bDeviceSubClass=2;
    descriptor.bDeviceProtocol=1;
    descriptor.bMaxPacketSize0=64;
    descriptor.idVendor=id.vid; descriptor.idProduct=id.pid;
    descriptor.bcdDevice=0x0100;
    descriptor.iManufacturer=1; descriptor.iProduct=2; descriptor.iSerialNumber=3;
    descriptor.bNumConfigurations=1;
    identity=id; sectors=layout.value.blockCount;
    usb_phy_config_t cfg{};
    cfg.controller=USB_PHY_CTRL_OTG;
    cfg.target=USB_PHY_TARGET_INT;
    cfg.otg_mode=USB_OTG_MODE_DEVICE;
    cfg.otg_speed=USB_PHY_SPEED_FULL;
    static usb_phy_handle_t phy;
    if(usb_new_phy(&cfg,&phy)!=ESP_OK)return false;
    disk=&dev;
    if(!tusb_init())return false;
    return xTaskCreatePinnedToCore(usbTask,"usb_disk",4096,nullptr,12,nullptr,1)==pdPASS;
}
bool TinyUsbCdcStream::terminalReady() const noexcept {
    return tud_ready() && tud_cdc_connected();
}
io::Result<size_t> TinyUsbCdcStream::read(io::Bytes b) noexcept {
    size_t n=b.empty() || !tud_ready()?0:tud_cdc_read(b.data(),b.size());
    return {n==b.size()?io::Status::Ok:io::Status::WouldBlock,n};
}
io::Result<size_t> TinyUsbCdcStream::write(io::ConstBytes b) noexcept {
    if(b.empty())return {io::Status::Ok,0};
    if(!tud_ready() || sending.exchange(true))return {io::Status::WouldBlock,0};
    size_t n=tud_cdc_write(b.data(),std::min<size_t>(64,b.size()));
    if(n)tud_cdc_write_flush();
    else sending=false;
    return {n==b.size()?io::Status::Ok:io::Status::WouldBlock,n};
}
io::Status TinyUsbCdcStream::sync() noexcept {
    return sending.load()?io::Status::WouldBlock:io::Status::Ok;
}
}
