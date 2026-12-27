#include "../tests/check.hpp"
#include <task/events.hpp>
#include <task/queue.hpp>
#include <thread>

enum class UI : std::uint32_t { Reply = 1, Changed = 2 };
int main() {
    task::Events<UI> events;
    task::Queue<int, 8> replies(events.notifier<UI::Reply>());
    task::Queue<int, 1> commands;
    auto changed = events.notifier<UI::Changed>();
    task::Mutex mutex;
    int state = 0;
    CHECK(commands.push(7));
    std::thread producer([&] {
        int command{};
        CHECK(commands.pop(command));
        {
            task::Guard lock(mutex);
            state = command;
        }
        changed();
        for (int i = 0; i < 8; ++i)
            CHECK(replies.push(i));
    });
    producer.join(); // Force the whole burst to coalesce.
    int count = 0, timers = 0, snapshot = 0;
    while (count < 8) {
        auto flags = events.wait(500);
        if (flags.has(UI::Changed)) {
            task::Guard lock(mutex);
            snapshot = state;
        }
        CHECK(flags.has(UI::Reply));
        int reply = 0, n = 0;
        while (n < 3 && replies.pop(reply)) {
            CHECK(reply == count);
            ++count;
            ++n;
        }
        if (n == 3)
            events.notify(UI::Reply);
        ++timers;
    }
    CHECK(snapshot == 7 && timers == 3 && !events.wait(0).has(UI::Reply));
}
