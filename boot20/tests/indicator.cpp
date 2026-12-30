#include <boot/indicator.hpp>
#include <cassert>
using namespace boot;
struct Device final: IFirmwareUpdate {
    Status response=Status::Ok;
    Capabilities capabilities()const noexcept override{return {65536,1};}
    Status begin(ImageInfo)noexcept override{return response;}
    Status write(uint32_t,io::ConstBytes)noexcept override{return response;}
    Status finish()noexcept override{return response;}
    Status activate()noexcept override{return response;}
    void abort()noexcept override{}
};
struct Screen {
    Indicator last;
    unsigned notifications{};
    void start(ImageInfo){}
    void operator()(Indicator v){last=v;++notifications;}
};
int main(){
    Indicator v;
    assert(v.percent()==Indicator::unknown && !v.led(1));
    v.stage=Stage::Failed;
    assert(v.led(0) && !v.led(110) && v.led(240) && v.led(450) && !v.led(650));
    v.stage=Stage::Writing;
    v.total=UINT32_MAX;
    for(unsigned i=0;i<1000;++i){
        v.done=i*(UINT32_MAX/1000);
        assert(v.percent()==uint64_t(v.done)*100/v.total);
    }
    Device device;
    Screen screen;
    ObservedUpdate<Screen> observed(device,screen);
    UpdateManager<16> m(observed);
    const uint8_t bytes[]={1,2};
    assert(m.begin(1,{4,{}})==Status::Ok);
    assert(screen.last.stage==Stage::Writing && !screen.last.percent());
    assert(m.write(1,0,bytes)==Status::Ok && screen.last.percent()==50);
    auto prev=screen.notifications;
    assert(m.write(1,0,bytes)==Status::Ok && screen.notifications==prev);
    device.response=Status::WouldBlock;
    assert(m.write(1,2,bytes)==Status::WouldBlock && screen.last.percent()==50);
    device.response=Status::IoError;
    assert(m.write(1,2,bytes)==Status::IoError && screen.last.stage==Stage::Failed);
    assert(screen.last.status==Status::IoError && !m.busy());
    device.response=Status::Ok;
    assert(m.begin(1,{2,{}})==Status::Ok);
    m.disconnect(1);
    assert(screen.last.stage==Stage::Interrupted);
    assert(m.begin(1,{2,{}})==Status::Ok && m.write(1,0,bytes)==Status::Ok);
    assert(m.finish(1)==Status::Ok && screen.last.stage==Stage::Verifying);
    assert(m.activate(1)==Status::Ok && screen.last.stage==Stage::Restarting);
    assert(screen.last.percent()==100);
}
