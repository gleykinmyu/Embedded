#include <atomic>
#include <barrier>
#include <job/job.hpp>
#include <mutex>
#include <semaphore>
#include <thread>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            std::abort();                                                                          \
    } while (false)
using namespace job;
template<class T, std::size_t N>
struct Ring {
    std::mutex mutex;
    T data[N];
    size_t head{}, count{};
    std::counting_semaphore<N> available{0};
    bool push(T p) {
        std::lock_guard lock(mutex);
        if (count == N)
            return false;
        data[(head + count++) % N] = p;
        available.release();
        return true;
    }
    T wait() {
        available.acquire();
        std::lock_guard lock(mutex);
        --count;
        return data[head++ % N];
    }
};
std::atomic<int> g_runs{}, g_sent{}, g_received{};
std::barrier g_gate(2);
template<int K>
struct Op {
    int n{};
    bool pause{};
    std::thread::id owner = std::this_thread::get_id();
    int execute() const {
        CHECK(owner != std::this_thread::get_id());
        if (pause) {
            g_gate.arrive_and_wait();
            g_gate.arrive_and_wait();
        }
        ++g_runs;
        return n + K;
    }
};
template<int K>
struct Owner {
    Ring<IJob*, 2> done;
    Adapter<Ring, 2, 2> ret{done};
    Op<K> op;
    using J = Job<Op<K>>;
    static_assert(
        !std::is_constructible_v<J, Op<K>&&, IJobQueue&, IJobQueue&, typename J::Callback>);
    J first, second;
    void receive(const int& n) {
        CHECK(std::this_thread::get_id() == op.owner && op.n + K == n);
        CHECK(!first.submit() && !second.submit());
        ++g_received;
    }
    void last(const int& n) {
        CHECK(std::this_thread::get_id() == op.owner && op.n + K == n && !second.submit());
        ++g_received;
    }
    Owner(IJobQueue& in)
        : first(op, in, ret, J::Callback::template create<Owner, &Owner::receive>(*this)),
          second(op, in, ret, J::Callback::template create<Owner, &Owner::last>(*this)) {}
    void deliver() {
        CHECK(done.wait() == &first && !first.submit());
        first.finish();
        CHECK(done.wait() == &second);
        second.finish();
        CHECK(!first.busy() && !second.busy());
    }
    void stress() {
        for (int i = 0; i < 10000; ++i) {
            op.n = i;
            CHECK(first.submit() && !first.submit() && second.submit());
            g_sent += 2;
            deliver();
        }
    }
};
int main() {
    Ring<IJob*, 1> small;
    Adapter<Ring, 1> a(small);
    Owner<1> o(a);
    o.op.pause = true;
    CHECK(o.first.submit() && !o.first.submit() && !o.second.submit() && !o.second.busy());
    std::thread worker([&] {
        small.wait()->run();
        small.wait()->run();
    });
    for (auto j : {&o.first, &o.second}) {
        g_gate.arrive_and_wait();
        CHECK(!j->submit());
        if (j == &o.first)
            CHECK(o.second.submit());
        g_gate.arrive_and_wait();
    }
    worker.join();
    CHECK(o.done.count == 2);
    o.deliver();
    Ring<IJob*, 4> input;
    Adapter<Ring, 4> in(input);
    std::thread x([&] { Owner<2>(in).stress(); }), y([&] { Owner<3>(in).stress(); });
    for (int i = 0; i < 40000; ++i)
        input.wait()->run();
    x.join();
    y.join();
    CHECK(g_sent == 40000 && g_runs == 40002 && g_received == 40002);
}
