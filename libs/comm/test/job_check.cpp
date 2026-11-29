/**
 * @file job_check.cpp
 * @brief Unit-тесты JobList, TimedJobList и JobListNet.
 *
 *   make -C libs/comm/test job-check
 */

#include <cstdint>
#include <cstdio>
#include <new>
#include <type_traits>

#include "comm/job.hpp"
#include "comm/job_net.hpp"
#include "comm/timed_job.hpp"
#include "comm/tx_job.hpp"

namespace {

int g_ok = 0;
int g_fail = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (cond) {                                                            \
            ++g_ok;                                                            \
        } else {                                                               \
            ++g_fail;                                                          \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                      \
    } while (0)

using St = comm::Job::Status;
using NetList = comm::JobListNet<>;
using TimedList = comm::TimedJobList<>;

constexpr MISC::time_t kTimeout = 100u;

static_assert(static_cast<uint8_t>(St::Idle) == 0u, "Idle");
static_assert(static_cast<uint8_t>(St::Queued) == 1u, "Queued");
static_assert(static_cast<uint8_t>(St::Active) == 2u, "Active");
static_assert(static_cast<uint8_t>(St::Ok) == 3u, "Ok");
static_assert(static_cast<uint8_t>(St::Failed) == 4u, "Failed");
static_assert(static_cast<uint8_t>(St::Timeout) == 5u, "Timeout");
static_assert(static_cast<uint8_t>(St::Aborted) == 6u, "Aborted");
static_assert(!std::is_polymorphic<comm::Job>::value, "Job");
static_assert(!std::is_polymorphic<comm::TimedJob>::value, "TimedJob");
static_assert(!std::is_polymorphic<comm::JobNet>::value, "JobNet");
static_assert(!std::is_polymorphic<comm::TxJob>::value, "TxJob");
static_assert(sizeof(comm::TxJob) == sizeof(comm::Job), "TxJob");
static_assert(sizeof(comm::JobList<comm::Job>) == 3u * sizeof(mem::List<comm::Job>), "JobList");

struct Owner : comm::IJobOwner {
    int calls = 0;
    comm::Job* last = nullptr;
    St lastStatus = St::Idle;
    comm::JobList<comm::Job>* resubmit = nullptr;
    comm::JobList<comm::Job>* tickFromDone = nullptr;
    bool resubmitOk = false;

    void onDone(comm::Job& done) noexcept override
    {
        ++calls;
        last = &done;
        lastStatus = done.status();
        if (resubmit != nullptr) {
            comm::JobList<comm::Job>* const to = resubmit;
            resubmit = nullptr;
            resubmitOk = to->submit(done);
        }
        if (tickFromDone != nullptr) {
            comm::JobList<comm::Job>* const list = tickFromDone;
            tickFromDone = nullptr;
            list->tick();
        }
    }
};

struct WriteJob : comm::Job {
    int block = 0;
};

void test_submit_and_fifo()
{
    std::puts("CASE submit, отказ занятой, FIFO");
    comm::JobList<comm::Job> jobs;
    comm::Job a, b, c;
    CHECK(a.status() == St::Idle && !a.isBusy());
    CHECK(jobs.submit(a) && jobs.submit(b) && jobs.submit(c));
    CHECK(a.status() == St::Queued && jobs.nextQueued() == &a);
    CHECK(!jobs.submit(a));
    CHECK(a.status() == St::Queued && a.isBusy());
    CHECK(jobs.start(a) && jobs.start(b));
    CHECK(a.status() == St::Active && b.status() == St::Active);
    CHECK(jobs.nextQueued() == &c);
    CHECK(jobs.finish(b, St::Ok));
    CHECK(b.status() == St::Ok && b.isBusy() && a.status() == St::Active);
    CHECK(jobs.empty() == false);
}

void test_foreign_and_fsm()
{
    std::puts("CASE чужая задача и недопустимые переходы");
    comm::JobList<comm::Job> ours;
    comm::JobList<comm::Job> other;
    comm::Job job, idle;
    CHECK(!ours.start(idle) && idle.status() == St::Idle);
    CHECK(ours.submit(job));
    CHECK(!other.start(job) && !other.finish(job, St::Ok) && !other.cancel(job));
    CHECK(job.status() == St::Queued && ours.nextQueued() == &job);
    CHECK(ours.start(job));
    CHECK(!ours.start(job) && job.status() == St::Active);
    CHECK(!ours.finish(job, St::Queued));
    CHECK(!ours.finish(job, St::Active));
    CHECK(!ours.finish(job, St::Idle));
    CHECK(job.status() == St::Active && ours.nextQueued() == nullptr);
    CHECK(!other.finish(job, St::Failed) && !other.cancel(job));
    CHECK(ours.finish(job, St::Failed));
    CHECK(!ours.finish(job, St::Ok));
    CHECK(!ours.cancel(job));
}

void test_cancel_and_empty_done()
{
    std::puts("CASE cancel через finish, empty при _done");
    comm::JobList<comm::Job> jobs;
    Owner o;
    comm::Job queued, active, idle;
    queued.owner = active.owner = &o;
    CHECK(!jobs.cancel(idle));
    CHECK(jobs.submit(queued) && jobs.submit(active));
    CHECK(jobs.start(active));
    CHECK(jobs.cancel(queued));
    CHECK(o.calls == 1 && o.lastStatus == St::Aborted && !queued.isBusy());
    CHECK(jobs.finish(active, St::Ok));
    CHECK(jobs.empty() && active.isBusy() && o.calls == 1);
    jobs.tick();
    CHECK(o.calls == 2 && o.lastStatus == St::Ok && !active.isBusy() && jobs.empty());
    CHECK(jobs.cancel(active) == false);
}

void test_resubmit_snapshot_destroy()
{
    std::puts("CASE повтор из onDone, снимок доставки, уничтожение");
    comm::JobList<comm::Job> jobs;
    Owner o;
    comm::Job a, b;
    a.owner = b.owner = &o;
    CHECK(jobs.submit(a) && jobs.submit(b));
    CHECK(jobs.start(a) && jobs.start(b));
    CHECK(jobs.finish(a, St::Failed) && jobs.finish(b, St::Ok));
    o.resubmit = &jobs;
    o.tickFromDone = &jobs;
    jobs.tick();
    CHECK(o.calls == 2 && o.resubmitOk && a.status() == St::Queued && !b.isBusy());

    struct Killer : comm::IJobOwner {
        bool dead = false;
        void onDone(comm::Job& done) noexcept override
        {
            CHECK(!done.isBusy() && done.status() == St::Ok);
            done.~Job();
            dead = true;
        }
    };
    alignas(comm::Job) unsigned char raw[sizeof(comm::Job)];
    Killer killer;
    comm::JobList<comm::Job> once;
    auto* job = new (raw) comm::Job;
    job->owner = &killer;
    CHECK(once.submit(*job) && once.start(*job) && once.finish(*job, St::Ok));
    once.tick();
    CHECK(killer.dead && once.empty());
}

void test_nested_abort()
{
    std::puts("CASE вложенный abortAll из onDone");
    struct Re : comm::IJobOwner {
        comm::JobList<comm::Job>* jobs = nullptr;
        int calls = 0;
        void onDone(comm::Job&) noexcept override
        {
            ++calls;
            if (calls == 1 && jobs != nullptr) {
                jobs->abortAll();
            }
        }
    };
    comm::JobList<comm::Job> jobs;
    Re o;
    o.jobs = &jobs;
    comm::Job done, waiting;
    done.owner = waiting.owner = &o;
    CHECK(jobs.submit(done) && jobs.submit(waiting));
    CHECK(jobs.start(done) && jobs.finish(done, St::Ok));
    jobs.tick();
    CHECK(o.calls == 2);
    CHECK(done.status() == St::Ok && waiting.status() == St::Aborted);
    CHECK(!done.isBusy() && !waiting.isBusy() && jobs.empty());
}

void test_abort_all()
{
    std::puts("CASE abortAll");
    comm::JobList<comm::Job> jobs;
    Owner o;
    comm::Job a, b, c;
    a.owner = b.owner = c.owner = &o;
    CHECK(jobs.submit(a) && jobs.submit(b) && jobs.submit(c));
    CHECK(jobs.start(a));
    CHECK(jobs.finish(c, St::Ok));
    jobs.abortAll();
    CHECK(o.calls == 3 && jobs.empty());
    CHECK(a.status() == St::Aborted && b.status() == St::Aborted && c.status() == St::Ok);
    CHECK(!a.isBusy() && !b.isBusy() && !c.isBusy());
}

void test_typed_and_unlink()
{
    std::puts("CASE тип очереди и unlink без счётчика");
    comm::JobList<WriteJob> jobs;
    WriteJob w;
    w.block = 42;
    CHECK(jobs.submit(w));
    WriteJob* const n = jobs.nextQueued();
    CHECK(n == &w && n->block == 42);
    {
        comm::JobList<comm::Job> live;
        {
            comm::Job queued;
            CHECK(live.submit(queued));
            CHECK(live.start(queued));
        }
        CHECK(live.empty() && live.nextQueued() == nullptr);
        comm::Job next;
        CHECK(live.submit(next) && live.start(next));
        CHECK(next.status() == St::Active);
    }
}

void test_base_tick_has_no_timeout()
{
    std::puts("CASE базовый tick только доставляет");
    comm::JobList<comm::Job> jobs;
    Owner o;
    comm::Job a;
    a.owner = &o;
    CHECK(jobs.submit(a) && jobs.start(a));
    jobs.tick();
    CHECK(o.calls == 0 && a.status() == St::Active);
    CHECK(jobs.finish(a, St::Failed));
    jobs.tick();
    CHECK(o.calls == 1 && o.lastStatus == St::Failed);
}

void test_timed_deadline()
{
    std::puts("CASE TimedJob: срок, переполнение, выключенный таймер, повтор");
    TimedList jobs{kTimeout};
    Owner o;
    comm::TimedJob a;
    a.owner = &o;
    CHECK(jobs.submit(a) && jobs.start(a, 0u));
    jobs.tick(kTimeout - 1u);
    CHECK(o.calls == 0 && a.status() == St::Active);
    jobs.tick(kTimeout);
    CHECK(o.calls == 1 && o.lastStatus == St::Timeout && !a.isBusy());

    CHECK(jobs.submit(a) && jobs.start(a, 1000u));
    jobs.tick(1000u + kTimeout - 1u);
    CHECK(a.status() == St::Active);
    jobs.tick(1000u + kTimeout);
    CHECK(o.calls == 2 && o.lastStatus == St::Timeout);

    const MISC::time_t t0 = 0xFFFFFFF0u;
    CHECK(jobs.submit(a) && jobs.start(a, t0));
    jobs.tick(t0 + 50u);
    CHECK(o.calls == 2 && a.status() == St::Active);
    jobs.tick(t0 + kTimeout);
    CHECK(o.calls == 3 && o.lastStatus == St::Timeout);

    CHECK(jobs.submit(a));
    CHECK(jobs.start(a, 0u - kTimeout));
    jobs.tick(0u);
    CHECK(o.calls == 3 && a.status() == St::Active);
    jobs.tick(1u);
    CHECK(o.calls == 4 && o.lastStatus == St::Timeout);

    TimedList open{0u};
    comm::TimedJob b;
    b.owner = &o;
    CHECK(open.submit(b) && open.start(b, 0u));
    open.tick(0xFFFFFFFFu);
    CHECK(o.calls == 4 && b.status() == St::Active);
    CHECK(open.finish(b, St::Failed));
    open.tick(0u);
    CHECK(o.calls == 5 && o.lastStatus == St::Failed && !b.isBusy());
}

void test_timed_stop_on_transition()
{
    std::puts("CASE остановка срока при finish, cancel и новом start");
    TimedList jobs{kTimeout};
    Owner o;
    comm::TimedJob a;
    a.owner = &o;
    CHECK(jobs.submit(a) && jobs.start(a, 0u));
    CHECK(jobs.cancel(a));
    CHECK(o.calls == 1 && a.status() == St::Aborted && !a.isBusy());
    CHECK(jobs.submit(a) && jobs.start(a, 1000u));
    jobs.tick(kTimeout);
    CHECK(a.status() == St::Active && o.calls == 1);
    jobs.tick(1000u + kTimeout);
    CHECK(o.calls == 2 && o.lastStatus == St::Timeout);

    CHECK(jobs.submit(a) && jobs.start(a, 0u));
    CHECK(jobs.finish(a, St::Ok));
    jobs.tick(kTimeout);
    CHECK(o.calls == 3 && o.lastStatus == St::Ok);
    CHECK(jobs.submit(a) && jobs.start(a, 50u));
    jobs.tick(kTimeout);
    CHECK(a.status() == St::Active);
    jobs.tick(50u + kTimeout);
    CHECK(o.calls == 4 && a.status() == St::Timeout);
}

struct NetOwner : comm::IJobOwner {
    int calls = 0;
    St lastStatus = St::Idle;
    NetList* resubmit = nullptr;
    bool resubmitOk = false;
    void onDone(comm::Job& done) noexcept override
    {
        ++calls;
        lastStatus = done.status();
        if (resubmit != nullptr) {
            NetList* const to = resubmit;
            resubmit = nullptr;
            resubmitOk = to->submit(static_cast<comm::JobNet&>(done));
        }
    }
};

void test_net_retry_and_txn()
{
    std::puts("CASE JobNet: повторы, txn, findTxn, новый запуск");
    NetList jobs{kTimeout};
    NetOwner o;
    comm::JobNet a;
    a.owner = &o;
    a.txn = 7u;
    CHECK(jobs.submit(a));
    CHECK(a.attempts() == 0u);
    CHECK(jobs.findTxn(7u) == nullptr);
    CHECK(jobs.findTxnBusy(7u) == &a);
    CHECK(jobs.start(a, 1000u));
    CHECK(a.attempts() == 1u && a.txn == 7u && a.status() == St::Active);
    CHECK(jobs.findTxn(7u) == &a && jobs.findTxn(8u) == nullptr);
    CHECK(jobs.finish(a, St::Ok));
    CHECK(o.calls == 0 && a.isBusy() && jobs.empty());
    jobs.tick(1001u);
    CHECK(o.calls == 1 && o.lastStatus == St::Ok && a.isOk() && !a.isBusy());

    a.retries = 1u;
    a.txn = 1u;
    CHECK(jobs.submit(a) && a.attempts() == 0u);
    CHECK(jobs.start(a, 0u));
    jobs.tick(kTimeout - 1u);
    CHECK(a.status() == St::Active && o.calls == 1);
    jobs.tick(kTimeout);
    CHECK(a.status() == St::Queued && jobs.nextQueued() == &a && a.txn == 1u);
    jobs.tick(kTimeout);
    CHECK(a.status() == St::Queued && o.calls == 1);
    CHECK(jobs.start(a, kTimeout));
    CHECK(a.attempts() == 2u && jobs.findTxn(1u) == &a);
    jobs.tick(2u * kTimeout);
    CHECK(o.calls == 2 && o.lastStatus == St::Timeout && a.attempts() == 2u);

    comm::JobNet once;
    once.owner = &o;
    once.txn = 3u;
    CHECK(jobs.submit(once) && jobs.start(once, 0u));
    jobs.tick(kTimeout);
    CHECK(o.calls == 3 && once.status() == St::Timeout && once.attempts() == 1u);

    comm::JobNet again;
    again.owner = &o;
    again.retries = 1u;
    again.txn = 4u;
    CHECK(jobs.submit(again) && jobs.start(again, 0u));
    jobs.tick(kTimeout);
    CHECK(again.status() == St::Queued && again.attempts() == 1u);
    CHECK(jobs.start(again, kTimeout));
    CHECK(jobs.finish(again, St::Ok));
    jobs.tick(kTimeout + 1u);
    CHECK(again.isOk() && again.attempts() == 2u && again.txn == 4u);

    comm::JobNet queued;
    queued.txn = 5u;
    comm::JobNet active;
    active.txn = 6u;
    CHECK(jobs.submit(queued) && jobs.submit(active) && jobs.start(active, 0u));
    CHECK(jobs.findTxnBusy(5u) == &queued && jobs.findTxn(5u) == nullptr);
    CHECK(jobs.findTxnBusy(6u) == &active);
}

void test_net_attempt_limit()
{
    std::puts("CASE лимит попыток");
    NetList jobs{1u};
    comm::JobNet bad;
    bad.retries = 254u;
    bad.txn = 4u;
    CHECK(!jobs.submit(bad));
    CHECK(!bad.isBusy() && bad.status() == St::Idle && bad.attempts() == 0u && bad.txn == 4u);
    bad.retries = 255u;
    CHECK(!jobs.submit(bad));
    CHECK(bad.attempts() == 0u && bad.status() == St::Idle);

    comm::JobNet full;
    full.retries = NetList::kMaxRetries;
    full.txn = 9u;
    CHECK(jobs.submit(full));
    MISC::time_t now = 0u;
    for (int i = 0; i < 254; ++i) {
        CHECK(jobs.start(full, now));
        CHECK(full.attempts() == static_cast<uint8_t>(i + 1));
        CHECK(full.txn == 9u);
        now += 1u;
        jobs.tick(now);
        if (i + 1 < 254) {
            CHECK(full.status() == St::Queued);
        }
    }
    CHECK(full.status() == St::Timeout && full.attempts() == 254u && !full.isBusy());
    CHECK(jobs.submit(full) && full.attempts() == 0u);
    CHECK(jobs.start(full, now));
    CHECK(!jobs.submit(full) && full.attempts() == 1u && full.status() == St::Active);
}

void test_two_active_window()
{
    std::puts("CASE два Active и повтор одного");
    NetList jobs{kTimeout};
    comm::JobNet a, b;
    a.txn = 1u;
    b.txn = 2u;
    b.retries = 1u;
    CHECK(jobs.submit(a) && jobs.submit(b));
    CHECK(jobs.nextQueued() == &a);
    CHECK(jobs.start(a, 50u));
    CHECK(a.status() == St::Active && jobs.nextQueued() == &b);
    CHECK(jobs.start(b, 0u));
    CHECK(a.status() == St::Active && b.status() == St::Active && jobs.nextQueued() == nullptr);
    jobs.tick(kTimeout);
    CHECK(a.status() == St::Active && b.status() == St::Queued);
    CHECK(jobs.nextQueued() == &b && jobs.findTxn(1u) == &a && jobs.findTxn(2u) == nullptr);
}

} // namespace

int main()
{
    std::printf("sizeof host ListNode=%zu Job=%zu TimedJob=%zu JobNet=%zu TxJob=%zu "
                "JobList=%zu TimedJobList=%zu JobListNet=%zu\n",
                sizeof(mem::ListNode), sizeof(comm::Job), sizeof(comm::TimedJob), sizeof(comm::JobNet),
                sizeof(comm::TxJob), sizeof(comm::JobList<comm::Job>), sizeof(TimedList), sizeof(NetList));
    std::puts("comm::JobList / TimedJobList / JobListNet");
    test_submit_and_fifo();
    test_foreign_and_fsm();
    test_cancel_and_empty_done();
    test_resubmit_snapshot_destroy();
    test_nested_abort();
    test_abort_all();
    test_typed_and_unlink();
    test_base_tick_has_no_timeout();
    test_timed_deadline();
    test_timed_stop_on_transition();
    test_net_retry_and_txn();
    test_net_attempt_limit();
    test_two_active_window();
    std::printf("  ok=%d fail=%d\n", g_ok, g_fail);
    return g_fail == 0 ? 0 : 1;
}
