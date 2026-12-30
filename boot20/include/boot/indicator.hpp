#pragma once
#include "update.hpp"

namespace boot {
// UI-neutral values. A zero total means unknown, not zero percent.
enum class Stage : uint8_t {
    Idle, Copying, AwaitEject, Checking, Writing, Verifying, Restarting,
    Confirming, Success, Failed, Interrupted, RolledBack
};
struct Indicator {
    Stage stage{Stage::Idle};
    Status status{Status::Ok};
    uint32_t done{},total{};
    static constexpr uint8_t unknown=255;
    uint8_t percent() const {
        if(stage==Stage::Success)return 100;
        if(!total)return unknown;
        if(done>=total)return 100;
        if(done<=UINT32_MAX/100)return uint8_t(done*100/total);
        // Only very large images need the overflow-safe search.
        unsigned lo=0,hi=100;
        while(hi-lo>1){
            unsigned mid=(hi+lo)/2;
            if((total/100)*mid+((total%100)*mid+99)/100<=done)lo=mid;
            else hi=mid;
        }
        return uint8_t(lo);
    }
    // Active-high logical output. No GPIO, timer or delay dependency.
    bool led(uint32_t ms) const {
        switch(stage){
        case Stage::Idle:return false;
        case Stage::Success:return true;
        case Stage::Failed:case Stage::Interrupted:case Stage::RolledBack:
            return ms%1600<600 && ms%1600%200<100;
        case Stage::AwaitEject:return ms%1200<150;
        case Stage::Checking:case Stage::Verifying:case Stage::Confirming:
            return ms%160<80;
        default:return ms%500<250;
        }
    }
};

// Optional backend decorator. The sink receives borrowed metadata only
// during begin. Calls run on the serialized manager task, never an ISR.
template<class Sink>
class ObservedUpdate final: public IFirmwareUpdate {
    IFirmwareUpdate& inner;
    Sink& sink;
    uint32_t total{},done{};
    bool failed{};
    void emit(Stage stage,Status status=Status::Ok){
        sink(Indicator{stage,status,done,total});
    }
    Status check(Status s){
        if(s!=Status::Ok && s!=Status::WouldBlock){failed=true;emit(Stage::Failed,s);}
        return s;
    }
public:
    ObservedUpdate(IFirmwareUpdate& target,Sink& output):inner(target),sink(output){}
    Capabilities capabilities()const noexcept override{return inner.capabilities();}
    Status begin(ImageInfo info)noexcept override{
        done=0;total=info.size;failed=false;
        sink.start(info);
        emit(Stage::Checking);
        auto s=check(inner.begin(info));
        if(s==Status::Ok)emit(Stage::Writing);
        return s;
    }
    Status write(uint32_t offset,io::ConstBytes bytes)noexcept override{
        auto s=check(inner.write(offset,bytes));
        if(s==Status::Ok){done=offset+bytes.size();emit(Stage::Writing);}
        return s;
    }
    Status finish()noexcept override{
        emit(Stage::Verifying);
        return check(inner.finish());
    }
    Status activate()noexcept override{
        auto s=check(inner.activate());
        if(s==Status::Ok)emit(Stage::Restarting);
        return s;
    }
    void abort()noexcept override{
        inner.abort();
        if(!failed)emit(Stage::Interrupted);
    }
    Status confirm()noexcept override{return inner.confirm();}
};
} // namespace boot
