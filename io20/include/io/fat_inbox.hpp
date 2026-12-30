#pragma once
#include "readonly_fat.hpp"

namespace io::block {
// Volatile FAT16, 2.25 MiB. Transport must freeze writes before open().
// Only regular root entries with an exact 11-byte DOS name are imported.
class FatInbox final : public IBlockDevice {
    static constexpr uint32_t sectors=4608, dataStart=67;
    Bytes memory{};
    void (*observe)(ConstBytes){};
    static uint32_t le(const uint8_t* p){return p[0]|(uint32_t(p[1])<<8);}
    static uint32_t sizeOf(const uint8_t* p){return le(p+28)|(le(p+30)<<16);}
    static bool valid(uint32_t c){return c>=2 && c<sectors-dataStart+2;}
    uint32_t next(uint32_t c) const {return le(memory.data()+512+2*c);}
    bool range(Address first,size_t bytes) const {
        return !memory.empty() && !(bytes%512) && first<sectors && bytes/512<=sectors-first;
    }
public:
    static constexpr size_t capacity=size_t(sectors)*512;
    struct File {
        const FatInbox* volume{};
        uint32_t first{},size{};
        struct Cursor {
            const FatInbox* volume;
            uint32_t cluster,remaining,offset;
            ConstBytes take(size_t limit){
                if(!volume || !remaining || !valid(cluster))return {};
                const auto n=std::min<size_t>({limit,remaining,512-offset});
                auto result=volume->memory.subspan((dataStart+cluster-2)*512+offset,n);
                remaining-=n;
                offset+=n;
                if(offset==512 && remaining){cluster=volume->next(cluster);offset=0;}
                return result;
            }
        };
        Cursor cursor()const{return {volume,first,size,0};}
    };
    // Receives borrowed data sectors in the transport task. Writes may
    // repeat or arrive out of order; this is activity, not file completion.
    void onDataWrite(void (*callback)(ConstBytes)){observe=callback;}
    bool format(Bytes ram,uint32_t serial,const char (&label)[12]){
        if(ram.size()!=capacity)return false;
        memory=ram;
        std::fill(ram.begin(),ram.end(),0);
        ReadOnlyFat empty(label,serial);
        empty.initialize(0);
        empty.read(0,ram.first(dataStart*512),0);
        ram[19]=uint8_t(sectors);ram[20]=uint8_t(sectors>>8);
        return true;
    }
    // Detect ambiguous updates, truncation, cycles, geometry changes and
    // mismatched FAT copies before the consumer begins any flash operation.
    Status open(const char (&a)[12], const char (&b)[12], File& file,bool& second)const{
        file={};second=false;
        if(memory.empty())return Status::NotReady;
        auto p=memory.data();
        if(le(p+11)!=512 || p[13]!=1 || le(p+14)!=1 || p[16]!=2 || le(p+17)!=32 ||
           le(p+19)!=sectors || le(p+22)!=32 || le(p+510)!=0xaa55 ||
           std::memcmp(p+512,p+33*512,32*512))return Status::DataError;
        const uint8_t* found=nullptr;
        for(unsigned i=0;i<32;++i){
            auto e=p+65*512+i*32;
            if(!*e)break;
            if(*e==0xe5 || (e[11]&0x18))continue;
            bool match=!std::memcmp(e,b,11);
            if(!match && std::memcmp(e,a,11))continue;
            if(found)return Status::DataError;
            found=e;second=match;
        }
        if(!found)return Status::NotReady;
        uint32_t first=le(found+26),size=sizeOf(found),c=first;
        if(!size || size>(sectors-dataStart)*512 || le(found+20))return Status::DataError;
        for(uint32_t i=0;i<size;i+=512){
            if(!valid(c))return Status::DataError;
            c=next(c);
        }
        if(c<0xfff8)return Status::DataError;
        file={this,first,size};
        return Status::Ok;
    }
    State state()const noexcept override{return memory.empty()?State::Uninitialized:State::Ready;}
    Result<Layout> layout()const noexcept override{return {syncStatus(),{512,sectors}};}
    Status syncStatus()const{return memory.empty()?Status::NotReady:Status::Ok;}
    Status initialize(misc::Millis) noexcept override{return syncStatus();}
    void deinitialize() noexcept override{memory={};}
    Status read(Address first,Bytes dst,misc::Millis) noexcept override{
        if(!range(first,dst.size()))return Status::OutOfRange;
        std::memcpy(dst.data(),memory.data()+first*512,dst.size());return Status::Ok;
    }
    Status write(Address first,ConstBytes src,misc::Millis) noexcept override{
        if(!range(first,src.size()))return Status::OutOfRange;
        std::memcpy(memory.data()+first*512,src.data(),src.size());
        if(observe)for(size_t i=0;i<src.size();i+=512)
            if(first+i/512>=dataStart)observe(src.subspan(i,512));
        return Status::Ok;
    }
    Status sync(misc::Millis) noexcept override{return syncStatus();}
};
} // namespace io::block
