#pragma once
#include <console/console.hpp>
#include "diskio.hpp"
#include "fat.hpp"

namespace storage {
using svc::Text;
using svc::Reply;
using io::fs::FatVolume;
using io::fs::FormatOptions;
using Status = io::fs::Status;

struct Target {
    Text name, label;
    FatVolume& volume;
    bool (*released)(void*) noexcept;
    void* context;
    bool mbr;
    bool (*publish)(void*) noexcept {};
};

class Commands {
    std::span<const Target> targets;
    std::span<const io::fatfs::Disk> disks;
    io::Bytes scratch;
    static Text token(Text& input) noexcept {
        auto word = input.substr(0, input.find(' '));
        input.remove_prefix(word.size());
        while (input.starts_with(' '))
            input.remove_prefix(1);
        return word;
    }
    static void report(Reply& r, Status s) noexcept {
        switch (s) {
        case Status::Ok:
            r.add("OK");
            break;
        case Status::Busy:
            r.add("ERR busy");
            break;
        case Status::NotReady:
            r.add("ERR unavailable");
            break;
        case Status::WriteProtected:
            r.add("ERR protected");
            break;
        case Status::InvalidArgument:
            r.add("ERR geometry");
            break;
        case Status::Unsupported:
            r.add("ERR unsupported");
            break;
        case Status::Corrupted:
            r.add("ERR filesystem");
            break;
        default:
            r.field("ERR fs=", static_cast<uint32_t>(s));
        }
    }

public:
    Commands(std::span<const Target> t, std::span<const io::fatfs::Disk> d, io::Bytes work)
        : targets(t), disks(d), scratch(work) {}
    void run(Reply& r, Text args) const noexcept {
        const auto op = token(args);
        bool list = op == "list";
        auto name = token(args);
        if (targets.size() != disks.size() || (list && !name.empty()))
            return r.add("ERR args");
        for (size_t i = 0; i < targets.size(); ++i) {
            auto& t = targets[i];
            if (!list && name != t.name)
                continue;
            const auto& disk = disks[i];
            if (!t.volume.usesDrive(i) || io::fatfs::boundDisk(i) != &disk)
                return r.add("ERR mapping");
            const auto state = disk.device.state();
            const bool local = t.released && t.released(t.context);
            if (list || (op == "info" && args.empty())) {
                if (list && i)
                    r.add("\r\n");
                r.add(t.name);
                if (state != io::block::State::Ready && state != io::block::State::ReadOnly)
                    r.add(" unavailable");
                else {
                    r.add(!local ? " usb" : t.volume.isMounted() ? " mounted" : " offline");
                    if (auto layout = disk.device.layout(); layout) {
                        r.field(" blocks=", layout.value.blockCount);
                        r.field(" bytes/block=", layout.value.blockSize);
                    }
                    if (state == io::block::State::ReadOnly)
                        r.add(" ro");
                }
                if (list)
                    continue;
                return;
            }
            if (!local)
                return r.add("ERR eject USB first");
            if (op == "export" && args.empty()) {
                if (t.volume.isMounted())
                    return r.add("ERR unmount first");
                if (disk.device.sync(disk.timeoutMs) != io::Status::Ok)
                    return r.add("ERR sync");
                return r.add(t.publish && t.publish(t.context) ? "OK" : "ERR export");
            }
            if (op == "mount" && args.empty())
                return report(r, t.volume.mount());
            if (op == "unmount" && args.empty())
                return report(r, t.volume.unmount());
            if (op != "format")
                return r.add("ERR args");
            auto type = token(args);
            using Type = FormatOptions::Type;
            FormatOptions options{Type::Auto, t.label, 0, t.mbr};
            if (type == "fat")
                options.type = Type::Fat12Or16;
            else if (type == "fat32")
                options.type = Type::Fat32;
            else if (type == "exfat")
                options.type = Type::ExFat;
            else if (type != "auto")
                return r.add("ERR type");
            if (t.volume.isMounted())
                return r.add("ERR unmount first");
            bool confirm = args.starts_with("ERASE-");
            if (confirm)
                args.remove_prefix(6);
            if (!confirm || args != name) {
                r.add("ERR confirm ERASE-");
                r.add(name);
                return;
            }
            if (state == io::block::State::ReadOnly)
                return r.add("ERR protected");
            if (state != io::block::State::Ready)
                return r.add("ERR unavailable");
            if (disk.device.sync(disk.timeoutMs) != io::Status::Ok)
                return r.add("ERR sync");
            return report(r, t.volume.format(options, scratch));
        }
        if (!list)
            r.add("ERR disk");
    }
};
}
