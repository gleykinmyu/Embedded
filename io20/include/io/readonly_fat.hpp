#pragma once
#include "block.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace io::block {
// Synthetic 4 MiB FAT16, one sector per cluster. All spans must stay
// immutable and accessible until deinitialize(). Names are padded DOS 8.3.
class ReadOnlyFat final : public IBlockDevice {
    static constexpr unsigned sectors=8192, dataStart=67;
    struct Entry { char name[11],longName[14]; ConstBytes data; unsigned first, count; };
    std::array<Entry, 15> files{};
    unsigned used=0, next=2;
    bool ready=false;
    char label[11];
    uint32_t id;
    static void put(uint8_t* p, unsigned v) {
        p[0]=uint8_t(v); p[1]=uint8_t(v>>8);
    }
    static void put32(uint8_t* p, uint32_t v) {
        put(p,v); put(p+2,v>>16);
    }
    static void longEntry(uint8_t* e,const Entry& f) {
        uint8_t sum=0;
        for(auto c:f.name)sum=uint8_t((sum>>1)+(sum<<7)+uint8_t(c));
        e[0]=0x41; e[11]=0x0f; e[13]=sum;
        constexpr unsigned positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
        auto n=std::strlen(f.longName);
        for(unsigned i=0;i<13;++i)put(e+positions[i],i>n?0xffff:uint8_t(f.longName[i]));
    }
    void sector(unsigned lba, uint8_t* p) const {
        std::memset(p,0,512);
        if(!lba){
            std::memcpy(p,"\xeb\x3c\x90" "MSDOS5.0",11);
            put(p+11,512); p[13]=1; put(p+14,1); p[16]=2;
            put(p+17,32); put(p+19,sectors); p[21]=0xf8;
            put(p+22,32); put(p+24,32); put(p+26,2);
            p[36]=0x80; p[38]=0x29; put32(p+39,id);
            std::memcpy(p+43,label,11); std::memcpy(p+54,"FAT16   ",8);
            p[510]=0x55; p[511]=0xaa;
        }else if(lba<=64){
            const unsigned base=((lba-1)%32)*256;
            if(!base){put(p,0xfff8);put(p+2,0xffff);}
            for(unsigned i=0;i<used;++i){
                const auto& f=files[i];
                auto end=f.first+f.count;
                for(unsigned c=std::max(base,f.first);c<std::min(base+256,end);++c)
                    put(p+2*(c-base),c+1==end?0xffff:c+1);
            }
        }else if(lba<67){
            if(lba==65){std::memcpy(p,label,11); p[11]=8;}
            unsigned entry=1;
            const unsigned base=16*(lba-65);
            for(unsigned i=0;i<used;++i){
                const auto& f=files[i];
                if(f.longName[0]){
                    if(entry/16==lba-65)longEntry(p+32*(entry-base),f);
                    ++entry;
                }
                unsigned index=entry++;
                if(index/16!=lba-65)continue;
                auto e=p+32*(index-base);
                std::memcpy(e,f.name,11); e[11]=0x21;
                put(e+24,0x21); // FAT epoch
                put(e+26,f.first); put32(e+28,f.data.size());
            }
        }else if(lba>=dataStart){
            unsigned c=lba-dataStart+2;
            for(unsigned i=0;i<used;++i){
                const auto& f=files[i];
                if(c<f.first || c>=f.first+f.count)continue;
                auto rest=f.data.subspan((c-f.first)*512);
                std::memcpy(p,rest.data(),std::min<size_t>(512,rest.size()));
                return;
            }
        }
    }
public:
    ReadOnlyFat(const char (&name)[12],uint32_t serial):id(serial){std::memcpy(label,name,11);}
    bool add(const char (&name)[12],ConstBytes data,const char* asciiName=""){
        if(!asciiName || std::strlen(asciiName)>13)return false;
        if(ready || used==files.size() || data.empty() ||
           data.size()>(sectors-dataStart+2-next)*512UL)return false;
        for(unsigned i=0;i<used;++i)if(!std::memcmp(name,files[i].name,11))return false;
        auto& f=files[used++];
        std::strcpy(f.longName,asciiName);
        std::memcpy(f.name,name,11); f.first=next; f.data=data;
        f.count=(data.size()+511)/512; next+=f.count;
        return true;
    }
    State state() const noexcept override {return ready?State::ReadOnly:State::Uninitialized;}
    Result<Layout> layout() const noexcept override {
        return {ready?Status::Ok:Status::NotReady,{512,sectors}};
    }
    Status initialize(misc::Millis) noexcept override {ready=true;return Status::Ok;}
    void deinitialize() noexcept override {ready=false;used=0;next=2;}
    Status read(Address first,Bytes b,misc::Millis) noexcept override {
        if(!ready)return Status::NotReady;
        if(b.size()%512)return Status::InvalidArgument;
        if(first>=sectors || b.size()/512>sectors-first)return Status::OutOfRange;
        for(size_t pos=0;pos<b.size();pos+=512)sector(first++,b.data()+pos);
        return Status::Ok;
    }
    Status write(Address,ConstBytes,misc::Millis) noexcept override {return Status::AccessDenied;}
    Status sync(misc::Millis) noexcept override {return ready?Status::Ok:Status::NotReady;}
};
} // namespace io::block
