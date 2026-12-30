#pragma once
#include "update.hpp"
#include <algorithm>
namespace boot {
// Feed a frozen file cursor into the existing serialized manager. No second
// image buffer. Cursor::take advances and returns a borrowed nonempty prefix.
template<class Manager,class Cursor>
class FileUpdate {
    Manager& manager;
    uint32_t id;
    Cursor cursor{};
    io::ConstBytes pending{};
    uint32_t offset{},size{};
    Status fail(Status s){
        manager.disconnect(id);
        pending={};
        return s;
    }
public:
    FileUpdate(Manager& m,uint32_t owner):manager(m),id(owner){}
    Status begin(Cursor src,uint32_t length,io::ConstBytes metadata){
        if(manager.busy())return Status::AccessDenied;
        auto s=manager.begin(id,{length,metadata});
        if(s==Status::Ok){cursor=src;offset=0;size=length;pending={};}
        return s;
    }
    // WouldBlock means call step again; Ok means hand off for activation.
    Status step(unsigned budget=16){
        if(!manager.owns(id))return Status::NotReady;
        while(offset<size && budget--){
            if(pending.empty())pending=cursor.take(std::min<size_t>(Manager::maxBlock,size-offset));
            if(pending.empty() || pending.size()>size-offset)return fail(Status::DataError);
            auto s=manager.write(id,offset,pending);
            if(s==Status::WouldBlock)return s;
            if(s!=Status::Ok)return fail(s);
            offset+=pending.size();pending={};
        }
        if(offset<size)return Status::WouldBlock;
        auto s=manager.finish(id);
        if(s==Status::Ok)s=manager.activate(id);
        if(s==Status::WouldBlock || s==Status::Ok)return s;
        return fail(s);
    }
};
} // namespace boot
