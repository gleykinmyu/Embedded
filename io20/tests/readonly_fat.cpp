#include <io/readonly_fat.hpp>
#include <cassert>
using namespace io;
static unsigned le(const uint8_t* p){return p[0]+256u*p[1];}
int main(){
    block::ReadOnlyFat disk("USB TEST   ",42);
    std::array<uint8_t,513> data{};
    data[0]=0xab;data[512]=0xcd;
    std::array<uint8_t,512> s{},t{};
    assert(disk.read(0,s,0)==Status::NotReady);
    assert(disk.add("IMAGE   BIN",data));
    assert(!disk.add("IMAGE   BIN",data));
    assert(!disk.add("TOOLONG TXT",s,"01234567890123"));
    assert(disk.add("PROJECT JSN",s,"PROJECT.JSON"));
    assert(disk.initialize(0)==Status::Ok);
    assert(disk.state()==block::State::ReadOnly);
    assert(!disk.add("OTHER   TXT",t));
    assert(disk.write(0,t,0)==Status::AccessDenied);
    assert(disk.read(0,t,0)==Status::Ok && le(&t[510])==0xaa55 && le(&t[19])==8192);
    assert(disk.read(1,t,0)==Status::Ok && le(&t[4])==3 && le(&t[6])==65535 && le(&t[8])==65535);
    auto fat=t;
    assert(disk.read(33,t,0)==Status::Ok && t==fat);
    assert(disk.read(65,t,0)==Status::Ok && le(&t[58])==2 && le(&t[60])==513);
    assert(t[64]==0x41 && t[75]==0x0f && t[65]=='P' && t[92]=='N' && t[94]==0);
    assert(!std::memcmp(t.data()+96,"PROJECT JSN",11));
    assert(disk.read(67,t,0)==Status::Ok && t[0]==0xab);
    assert(disk.read(68,t,0)==Status::Ok && t[0]==0xcd);
    for(size_t i=1;i<t.size();++i)assert(!t[i]);
    assert(disk.read(8191,t,0)==Status::Ok && t==s);
    assert(disk.read(8192,t,0)==Status::OutOfRange);
    assert(disk.read(8191,Bytes(t).first(1),0)==Status::InvalidArgument);
    disk.deinitialize();
    assert(disk.read(67,t,0)==Status::NotReady);
}
