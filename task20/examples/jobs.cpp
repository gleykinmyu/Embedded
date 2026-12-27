#include "../tests/check.hpp"
#include <barrier>
#include <job/job.hpp>
#include <task/events.hpp>
#include <task/queue.hpp>
#include <thread>

enum class Bit : std::uint32_t { Work = 1, Done = 2 };
constexpr int kRounds = 500;
std::barrier phase(3);
task::Events<Bit> worker;
task::Queue<job::IJob*, 4> input(worker.notifier<Bit::Work>());
job::Adapter<task::Queue, 4> executor(input);
std::thread::id workerId;
struct Read {
    int value;
    int execute() const {
        CHECK(std::this_thread::get_id() == workerId);
        return value;
    }
};
struct Write {
    int value;
    int execute() const {
        CHECK(std::this_thread::get_id() == workerId);
        return -value;
    }
};

struct Owner {
    task::Events<Bit> events;
    task::Queue<job::IJob*, 2> done{events.notifier<Bit::Done>()};
    // One Read and one Write can return before the owner runs.
    job::Adapter<task::Queue, 2, 1 + 1> back{done};
    std::thread::id id;
    int calls = 0;
    Read read;
    Write write;
    void receive(const int& result) {
        CHECK(std::this_thread::get_id() == id);
        CHECK(result == (calls % 2 ? -write.value : read.value));
        ++calls;
    }
    using Callback = job::Job<Read>::Callback;
    job::Job<Read> first{read, executor, back, Callback::create<Owner, &Owner::receive>(*this)};
    job::Job<Write> second{write, executor, back, Callback::create<Owner, &Owner::receive>(*this)};
    explicit Owner(int n) : read{n}, write{n + 1} {}
    void run() {
        id = std::this_thread::get_id();
        for (int r = 0; r < kRounds; ++r) {
            CHECK(!first.busy() && !second.busy());
            CHECK(first.submit() && first.busy() && !first.submit() && second.submit());
            phase.arrive_and_wait();
            phase.arrive_and_wait(); // Both return queues now at capacity.
            CHECK(events.wait(1000).has(Bit::Done));
            job::IJob* p;
            while (done.pop(p)) {
                CHECK(p->busy());
                p->finish();
            }
            CHECK(!first.busy() && !second.busy() && calls == 2 * (r + 1));
            phase.arrive_and_wait();
        }
    }
};
int main() {
    Owner a(1), b(10);
    // A separate full input must release the rejected job without a wakeup.
    task::Events<Bit> test;
    task::Queue<job::IJob*, 1> limited(test.notifier<Bit::Work>());
    job::Adapter<task::Queue, 1> small(limited);
    Read op{7};
    job::Job<Read> rejected(op, small, a.back, Owner::Callback::create<Owner, &Owner::receive>(a));
    CHECK(limited.push(nullptr) && test.wait(0).has(Bit::Work));
    CHECK(!rejected.submit() && !rejected.busy() && !test.wait(0).has(Bit::Work));
    std::thread x(&Owner::run, &a), y(&Owner::run, &b);
    workerId = std::this_thread::get_id();
    for (int r = 0; r < kRounds; ++r) {
        phase.arrive_and_wait();
        CHECK(worker.wait(1000).has(Bit::Work));
        job::IJob* p;
        int n = 0;
        while (input.pop(p)) {
            p->run();
            ++n;
        }
        CHECK(n == 4 && !worker.wait(0).has(Bit::Work));
        phase.arrive_and_wait();
        phase.arrive_and_wait();
    }
    x.join();
    y.join();
    CHECK(a.calls == 2 * kRounds && b.calls == 2 * kRounds);
}
