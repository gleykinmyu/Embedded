#pragma once
#include <io/stream.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
namespace svc {
using std::uint8_t;
using std::uint32_t;
using std::size_t;
using Text = std::string_view;
struct Counters {
    uint32_t calls{}, bad{}, longLines{}, full{}, lost{}, errors{}, peak{}, linePeak{}, blocked{},
        aborted{};
};
struct Work {
    size_t rx{}, tx{}, commands{};
    bool failed{};
};
struct Reply {
    char data[256];
    size_t size{};
    bool overflow{};
    void add(Text s) noexcept {
        if (overflow || s.size() > sizeof data - size) {
            overflow = true;
            return;
        }
        for (char c : s)
            data[size++] = c;
    }
    void number(uint32_t n) noexcept {
        char digits[10];
        size_t i = 10;
        do {
            digits[--i] = char('0' + n % 10);
            n /= 10;
        } while (n);
        add({digits + i, 10 - i});
    }
    void field(Text name, uint32_t n) noexcept {
        add(name);
        number(n);
    }
};
template<class View>
struct Command {
    Text name, usage;
    bool parameter;
    void (*run)(Reply&, Text, const View&, const Counters&, std::span<const Command>) noexcept;
    bool multipleArguments{};
};
template<class View>
class Console {
    using Table = std::span<const Command<View>>;
    static constexpr size_t byteBudget = 32;
    static constexpr size_t commandBudget = 2;
    Table table;
    char line[48];
    size_t length{}, offset{};
    Reply out{};
    Counters counts{};
    Text reject{};
    bool failed{}, enabled{}, pending{}, sendingEvent{};
    uint32_t eventId{};
    void seal() noexcept {
        counts.peak = std::max(counts.peak, uint32_t(out.size));
        offset = 0;
    }
    void finish(const View& view) noexcept {
        Text s(line, length);
        length = 0;
        while (s.starts_with(' '))
            s.remove_prefix(1);
        while (s.ends_with(' '))
            s.remove_suffix(1);
        if (!reject.empty()) {
            out.add(reject);
            reject = {};
        } else {
            auto pos = s.find(' ');
            auto name = s.substr(0, pos);
            s.remove_prefix(name.size());
            while (s.starts_with(' '))
                s.remove_prefix(1);
            auto it =
                std::find_if(table.begin(), table.end(), [&](auto& c) { return c.name == name; });
            const bool hasArgument = !s.empty();
            if (it == table.end())
                out.add("ERR unknown");
            else if (it->parameter != hasArgument ||
                     (!it->multipleArguments && s.find(' ') != Text::npos))
                out.add("ERR args");
            else {
                ++counts.calls;
                it->run(out, s, view, counts, table);
            }
        }
        out.add("\r\n.\r\n");
        if (out.overflow) {
            ++counts.full;
            out.size = 0;
            out.overflow = false;
            out.add("ERR space\r\n.\r\n");
        }
        seal();
    }
    bool feed(uint8_t b, const View& view) noexcept {
        if (b == '\r' || b == '\n') {
            if (reject.empty() && Text(line, length).find_first_not_of(' ') == Text::npos) {
                length = 0;
                return false;
            }
            finish(view);
            return true;
        }
        if (!reject.empty())
            return false;
        if (b == 8 || b == 127) {
            if (length)
                --length;
        } else if (b < 32 || b > 126) {
            reject = "ERR input";
            ++counts.bad;
        } else if (length == sizeof line) {
            reject = "ERR long";
            ++counts.longLines;
        } else {
            line[length++] = char(b);
            counts.linePeak = std::max(counts.linePeak, uint32_t(length));
        }
        return false;
    }
    bool fatal(io::Status status) noexcept {
        if (status == io::Status::Ok || status == io::Status::WouldBlock)
            return false;
        ++counts.errors;
        failed = true;
        return true;
    }

public:
    explicit Console(Table t) noexcept : table(t) {}
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;
    const Counters& stats() const noexcept { return counts; }
    bool outputPending() const noexcept {
        return offset < out.size || (pending && !length && reject.empty());
    }
    void reset() noexcept {
        if (length || !reject.empty() || out.size)
            ++counts.aborted;
        if (pending)
            ++counts.lost;
        if (sendingEvent)
            ++counts.lost;
        pending = sendingEvent = enabled = failed = false;
        length = offset = out.size = 0;
        out.overflow = false;
        reject = {};
    }
    void events(bool on) noexcept {
        enabled = on;
        if (!on && pending) {
            pending = false;
            ++counts.lost;
        }
    }
    void event(uint32_t id) noexcept {
        if (!enabled)
            return;
        if (pending) {
            ++counts.lost;
            return;
        }
        pending = true;
        eventId = id;
    }
    Work poll(io::IByteStream& link, const View& view) noexcept {
        Work w{};
        while (!failed && w.rx + w.tx < byteBudget) {
            auto room = byteBudget - w.rx - w.tx;
            if (offset < out.size) {
                auto n = std::min(room, out.size - offset);
                auto r = link.write({reinterpret_cast<const uint8_t*>(out.data + offset), n});
                offset += r.value;
                w.tx += r.value;
                if (offset == out.size) {
                    offset = out.size = 0;
                    sendingEvent = false;
                }
                if (fatal(r.status))
                    break;
                if (!r.value || r.status == io::Status::WouldBlock) {
                    ++counts.blocked;
                    break;
                }
                continue;
            }
            if (w.commands == commandBudget)
                break;
            uint8_t byte{};
            auto r = link.read({&byte, 1});
            w.rx += r.value;
            // A sticky UART error may accompany a byte whose position is uncertain.
            if (fatal(r.status))
                break;
            if (r.value) {
                if (feed(byte, view))
                    ++w.commands;
                if (r.status == io::Status::WouldBlock)
                    break;
                continue;
            }
            if (!pending || length || !reject.empty())
                break;
            pending = false;
            sendingEvent = true;
            out.field("! event ", eventId);
            out.add("\r\n");
            seal();
        }
        w.failed = failed;
        return w;
    }
};
}
