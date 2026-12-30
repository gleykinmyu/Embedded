#include <boot/file_update.hpp>
#include <io/fat_inbox.hpp>
#include <cassert>
#include <vector>

using namespace io;
using Volume=block::FatInbox;

struct Backend:boot::IFirmwareUpdate{
    std::vector<uint8_t> bytes;
    bool retry=true,fail=false,activated=false;
    boot::Capabilities capabilities()const noexcept override{return {65536,1};}
    Status begin(boot::ImageInfo)noexcept override{bytes.clear();return Status::Ok;}
    Status write(uint32_t pos,ConstBytes src)noexcept override{
        assert(pos==bytes.size());
        if(retry){retry=false;return Status::WouldBlock;}
        bytes.insert(bytes.end(),src.begin(),src.end());return Status::Ok;
    }
    Status finish()noexcept override{return fail?Status::DataError:Status::Ok;}
    Status activate()noexcept override{activated=true;return Status::Ok;}
    void abort()noexcept override{bytes.clear();}
};
int main(){
    std::vector<uint8_t> buf(Volume::capacity);
    Volume v;
    assert(v.format(buf,123,"P20UPDATE  "));
    Volume::File file;
    bool second=false;
    auto open=[&]{return v.open("SLOT    BIN","UPDATE  BIN",file,second);};
    assert(open()==Status::NotReady);
    auto root=buf.data()+65*512+32;
    std::memcpy(root,"UPDATE  BIN",11);
    root[26]=2;
    root[28]=1;root[29]=2;
    auto chain=[&](unsigned c,unsigned next){
        for(auto base:{512,33*512}){
            buf[base+2*c]=uint8_t(next);
            buf[base+2*c+1]=uint8_t(next>>8);
        }
    };
    chain(2,0xffff);
    assert(open()==Status::DataError); // truncated
    chain(2,2);
    assert(open()==Status::DataError);
    chain(2,0xfff7);
    assert(open()==Status::DataError);
    chain(2,17);chain(17,0xffff);
    buf[516]=5;
    assert(open()==Status::DataError); // FAT copies disagree
    chain(2,17);
    std::memcpy(root+32,"SLOT    BIN",11);
    assert(open()==Status::DataError);
    root[32]=0xe5;
    buf[67*512]=0x42;buf[82*512]=0xa5;
    assert(open()==Status::Ok && second && file.size==513);
    Backend backend;
    boot::UpdateManager<224> manager(backend);
    boot::FileUpdate<decltype(manager),Volume::File::Cursor> tx(manager,5);
    assert(manager.begin(1,{1,{}})==Status::Ok);
    assert(tx.begin(file.cursor(),513,{})==Status::AccessDenied && manager.owns(1));
    manager.disconnect(1);
    auto send=[&]{
        assert(tx.begin(file.cursor(),513,{})==Status::Ok);
        for(int i=0;i<10;++i){
            auto s=tx.step(1);
            if(s!=Status::WouldBlock)return s;
        }
        return Status::Timeout;
    };
    backend.fail=true;
    assert(send()==Status::DataError && !manager.busy() && !backend.activated);
    backend.fail=false;
    assert(send()==Status::Ok && manager.owns(5) && backend.activated);
    assert(backend.bytes.size()==513 && backend.bytes[0]==0x42 && backend.bytes[512]==0xa5);
    assert(v.format(buf,124,"P20UPDATE  ") && open()==Status::NotReady);
}
