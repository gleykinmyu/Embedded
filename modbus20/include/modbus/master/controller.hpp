#pragma once
#include "master.hpp"

namespace modbus::master {
// A discovery pass is complete only after an explicit end marker.
// Keep the table separate from the polling slots: a serial may share an RTU address.
template<unsigned Capacity>
struct Inventory {
    struct Entry {
        uint32_t serial;
        uint8_t id;
    };
    Entry entries[Capacity]{};
    unsigned size = 0;
    enum class Status { More, Complete, Conflict, Full, Failed };
    template<class M>
    Status collect(const M& m) {
        if (!m.scanReply())
            return Status::Failed;
        Entry e{};
        if (!m.discovered(e.serial, e.id))
            return Status::Complete;
        for (unsigned i = 0; i < size; ++i)
            if (entries[i].id == e.id || entries[i].serial == e.serial)
                return Status::Conflict;
        if (size == Capacity)
            return Status::Full;
        entries[size++] = e;
        return Status::More;
    }
};

enum class Mode : uint8_t { Ordinary, Auto };
struct Periods {
    uint32_t read = 100000, refresh = 1000000, events = 20000, probe = 10000000, retry = 500000;
};

// Optional, bounded FIFO. One command may precede each scheduled transaction.
// Completion must be collected before another write can be dispatched.
struct WriteCommand {
    uint8_t id, fc;
    uint16_t reg, value;
};
struct WriteCompletion {
    WriteCommand command{};
    Result result = Result::Idle;
    bool uncertain = false;
};
template<unsigned N>
struct PendingWrites {
    static_assert(N <= 255);
    WriteCommand commands[N]{};
    WriteCompletion done{};
    unsigned head = 0, count = 0;
    bool yield = false;
    bool ready() const { return count && done.result == Result::Idle; }
};
template<> struct PendingWrites<0> {};

// One slot per range. All times are wrapping microseconds. One owner of the UART.
// Events invalidate a snapshot. Only a successful complete read publishes a new one.
template<class Link, unsigned Slots, unsigned Width = 6, uint16_t Words = 16,
         unsigned Writes = 0>
class Controller {
    static_assert(Slots && Slots <= 247 && Width && Width <= 16 && Width <= Words, "slot bounds");
    static_assert(Words >= 5 && Width + 10 <= 9 + 2 * Words, "Fast frame capacity");

public:
    struct Range {
        uint16_t values[Width]{};
        uint32_t stamp = 0, readAt = 0, probeAt = 0;
        uint32_t readFailures = 0, probeFailures = 0;
        Result lastRead = Result::Idle, lastProbe = Result::Idle;
        uint16_t base = 0, mask = 0;
        uint8_t id = 0, fc = 0, count = 0;
        bool valid = false, automatic = false, probeNext = false;
        bool fresh(uint32_t now, uint32_t maxAge) const { return valid && now - stamp <= maxAge; }
        bool covered() const { return mask == uint16_t((1UL << count) - 1); }
    };
    struct Stats {
        uint32_t reads = 0, probes = 0, polls = 0, failures = 0, batches = 0, rejected = 0;
        uint32_t timeouts = 0, invalidFrames = 0, recoveries = 0, duplicates = 0;
    } stats;

private:
    enum class Task : uint8_t { None, Read, Probe, Events, Write };
    [[no_unique_address]] PendingWrites<Writes> writes;
    Master<Link, Words> master;
    Inbox<2 * Words - 3> inbox;
    Range ranges[Slots]{};
    Periods period;
    uint32_t nextEvent = 0, wakeAt = 0;
    unsigned used = 0, cursor = 0, current = 0;
    Task task = Task::None;
    bool started = false, preferEvent = true, sleeping = false;
    uint8_t first = 1;

    static bool due(uint32_t now, uint32_t target) { return now - target < 0x80000000UL; }
    uint8_t highestFast() const {
        uint8_t last = 0;
        for (unsigned i = 0; i < used; i++)
            if (ranges[i].mask && ranges[i].id > last)
                last = ranges[i].id;
        return last;
    }
    void invalidate(uint8_t id, Event e, uint32_t now) {
        for (unsigned i = 0; i < used; ++i) {
            Range& r = ranges[i];
            if (r.id != id)
                continue;
            if (e.type == 15) {
                r.mask = 0;
                r.probeAt = now;
            } else if (e.type != r.fc || e.address < r.base || e.address - r.base >= r.count)
                continue;
            r.valid = false;
            r.readAt = now;
        }
    }
    template<class Consumer>
    void handleEvents(uint32_t now, Consumer& consume) {
        using Delivery = typename decltype(inbox)::Delivery;
        auto result = inbox.accept(master, [&](uint8_t id, const uint8_t* p, uint8_t n) {
            // A valid notification makes the old read stale even when
            // the application cannot commit this batch yet.
            forEachEvent(p, n, [&](Event e) { invalidate(id, e, now); });
            return consume(id, p, n);
        });
        if (result == Delivery::Full) {
            ++stats.rejected;
            first = 1;
            nextEvent = now + period.retry;
            return;
        }
        if (result == Delivery::Duplicate)
            ++stats.duplicates;
        if (result == Delivery::Fresh)
            ++stats.batches;
        auto id = inbox.ack().id;
        first = id && id < highestFast() ? uint8_t(id + 1) : 1;
        nextEvent = id ? now : now + period.events;
    }
    template<class Consumer>
    void complete(uint32_t now, Result result, Consumer& consume) {
        bool ok = result == Result::Ok;
        if (!ok)
            ++stats.failures;
        if (result == Result::NoResponse)
            ++stats.timeouts;
        if (result == Result::InvalidFrame)
            ++stats.invalidFrames;
        if constexpr (Writes > 0) {
            if (task == Task::Write) {
                auto cmd = writes.commands[writes.head];
                writes.done = {cmd, result, master.uncertainWrite()};
                writes.head = (writes.head + 1) % Writes;
                --writes.count;
                writes.yield = true;
                if (ok || writes.done.uncertain) {
                    for (unsigned i = 0; i < used; ++i) {
                        auto& r = ranges[i];
                        if (r.id == cmd.id) {
                            r.valid = false;
                            r.readAt = now;
                        }
                    }
                }
                return;
            }
        }
        if (task == Task::Events) {
            ++stats.polls;
            if (ok)
                handleEvents(now, consume);
            else {
                first = 1;
                nextEvent = now + period.retry;
            }
            return;
        }
        Range& r = ranges[current];
        if (task == Task::Probe) {
            ++stats.probes;
            r.lastProbe = result;
            if (!ok)
                ++r.probeFailures;
            r.mask = 0;
            if (ok)
                for (unsigned j = 0; j < r.count; ++j)
                    if (master.subscribed(j))
                        r.mask |= uint16_t(1u << j);
            r.probeAt = now + period.probe;
            r.probeNext = false;
            if (!r.covered())
                r.readAt = now;
            return;
        }
        ++stats.reads;
        r.lastRead = result;
        if (!ok)
            ++r.readFailures;
        r.valid = ok;
        r.readAt = now + (ok ? (r.covered() ? period.refresh : period.read) : period.retry);
        r.probeNext = ok;
        if (!ok) {
            // One unanswered addressed read is enough to suspend all
            // ranges of this station. An exception is local to the range.
            for (unsigned i = 0; i < used; ++i) {
                auto& other = ranges[i];
                if (i != current && (result != Result::NoResponse || other.id != r.id))
                    continue;
                other.mask = 0;
                other.valid = other.probeNext = false;
                other.readAt = other.probeAt = r.readAt;
            }
            return;
        }
        for (unsigned j = 0; j < r.count; ++j) {
            if (r.fc <= 2) {
                bool b = false;
                master.bit(j, b);
                r.values[j] = b;
            } else
                r.values[j] = master.values()[j];
        }
        r.stamp = now;
    }
    bool dispatchWrite(uint32_t now) requires (Writes > 0) {
        auto& w = writes.commands[writes.head];
        task = Task::Write;
        sleeping = false;
        return master.submit(now, w.id, w.fc, w.reg, 1, &w.value);
    }
    bool dispatch(uint32_t now) {
        if constexpr (Writes > 0) {
            if (writes.ready() && !writes.yield)
                return dispatchWrite(now);
            writes.yield = false;
        }
        // A previous idle sweep found no work. Only tick() can change deadlines.
        if (sleeping && !due(now, wakeAt))
            return true;
        sleeping = false;
        uint32_t delay = 0x7fffffffUL;
        auto consider = [&](uint32_t target) {
            if (target - now < delay)
                delay = target - now;
        };
        bool active = inbox.ack().id || highestFast();
        if (!active)
            nextEvent = now;
        bool events = active && due(now, nextEvent);
        // At most one broadcast between two ready ranges.
        if (!events || !preferEvent) {
            for (unsigned k = 0; k < used; ++k) {
                current = cursor;
                cursor = (cursor + 1 == used) ? 0 : cursor + 1;
                Range& r = ranges[current];
                bool read = due(now, r.readAt);
                bool probe = r.automatic && r.valid && due(now, r.probeAt);
                if (!read && !probe) {
                    consider(r.readAt);
                    if (r.automatic && r.valid)
                        consider(r.probeAt);
                    continue;
                }
                preferEvent = true;
                if (probe && (!read || r.probeNext)) {
                    task = Task::Probe;
                    return master.subscribe(now, r.id, r.fc, r.base, r.count, 2);
                }
                task = Task::Read;
                return master.submit(now, r.id, r.fc, r.base, r.count);
            }
        }
        if (!events) {
            if constexpr (Writes > 0)
                if (writes.ready())
                    return dispatchWrite(now);
            if (active)
                consider(nextEvent);
            wakeAt = now + delay;
            sleeping = true;
            return true;
        }
        preferEvent = false;
        task = Task::Events;
        return master.pollEvents(now, inbox.ack(), first);
    }

public:
    explicit Controller(Link& link, Periods periods = {}) : master(link), period(periods) {}
    bool configureLine(uint32_t baud, uint8_t bits, uint32_t marginUs = 10000) {
        return !started && master.configureLine(baud, bits, marginUs);
    }
    bool add(uint8_t id, uint8_t fc, uint16_t base, uint8_t count, Mode mode = Mode::Auto) {
        if (started || used == Slots || !id || id > 247 || fc < 1 || fc > 4 || !count ||
            count > Width || uint32_t(base) + count > 65536UL)
            return false;
        for (unsigned i = 0; i < used; ++i) {
            auto& r = ranges[i];
            if (id == r.id && fc == r.fc && base < uint32_t(r.base) + r.count &&
                r.base < uint32_t(base) + count)
                return false;
        }
        Range& r = ranges[used++];
        r.id = id;
        r.fc = fc;
        r.count = count;
        r.base = base;
        r.automatic = mode == Mode::Auto && fc != 3;
        return true;
    }
    bool enqueue(WriteCommand w) requires (Writes > 0) {
        if (!used || !w.id || w.id > 247 || (w.fc != 5 && w.fc != 6) ||
            (w.fc == 5 && w.value > 1) || writes.count == Writes)
            return false;
        writes.commands[(writes.head + writes.count) % Writes] = w;
        ++writes.count;
        sleeping = false;
        return true;
    }
    bool takeWrite(WriteCompletion& out, bool discardPending = false) requires (Writes > 0) {
        if (writes.done.result == Result::Idle)
            return false;
        out = writes.done;
        writes.done = {};
        if (discardPending)
            writes.count = 0;
        sleeping = false;
        return true;
    }
    const Range* snapshot(unsigned index) const { return index < used ? &ranges[index] : nullptr; }
    bool recovering() const { return master.needsRecovery(); }
    template<class Recovery, class Consumer>
    Step tick(uint32_t now, Recovery&& recover, Consumer&& consume) {
        if (!started) {
            if (!used || (period.read | period.refresh | period.events | period.probe |
                          period.retry) >= 0x80000000UL)
                return Step::Error;
            nextEvent = now;
            for (unsigned i = 0; i < used; ++i)
                ranges[i].readAt = ranges[i].probeAt = now;
            started = true;
        }
        if (master.needsRecovery()) {
            auto s = recover(now);
            if (s == Step::Ready) {
                master.rearm();
                ++stats.recoveries;
            }
            return s == Step::Error ? Step::Error : Step::Pending;
        }
        if (!master.busy())
            return dispatch(now) ? Step::Pending : Step::Error;
        auto result = master.poll(now);
        if (result == Result::Pending)
            return Step::Pending;
        complete(now, result, consume);
        task = Task::None;
        return Step::Ready;
    }
};
} // namespace modbus::master
