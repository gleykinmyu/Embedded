#include <mem/intrusive_list.hpp>

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <ranges>
#include <utility>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::printf("line %d: %s\n", __LINE__, #expr);                                         \
            return false;                                                                          \
        }                                                                                          \
    } while (false)

struct Prefix {
    int pad = 42;
};
struct Job : Prefix, mem::ListNode {
    explicit Job(int id) : id(id) {}
    int id;
};
using List = mem::IntrusiveList<Job>;

class Service : private mem::ListNode {
    friend class mem::IntrusiveList<Service>;

public:
    int calls{};
};

static_assert(sizeof(mem::ListNode) == 2 * sizeof(void*));
static_assert(sizeof(List) == 2 * sizeof(void*));
static_assert(!std::is_copy_constructible_v<Job> && !std::is_move_constructible_v<Job>);
static_assert(!std::is_copy_constructible_v<List> && !std::is_move_constructible_v<List>);
static_assert(std::ranges::bidirectional_range<List>);
static_assert(std::ranges::bidirectional_range<const List>);
static_assert(std::is_convertible_v<List::iterator, List::const_iterator>);
static_assert(!std::is_convertible_v<List::const_iterator, List::iterator>);
static_assert(std::same_as<std::ranges::range_reference_t<const List>, const Job&>);

bool order(const List& list, std::initializer_list<int> expected) {
    return std::ranges::equal(list, expected, {}, &Job::id) &&
           std::ranges::equal(list | std::views::reverse, expected | std::views::reverse, {},
                              &Job::id);
}

bool basics() {
    Job a{1}, b{2}, c{3};
    List jobs, other;
    CHECK(jobs.empty() && !jobs.front() && !jobs.back() && !jobs.popFront() && !jobs.popBack());
    CHECK(jobs.pushBack(b) && jobs.pushFront(a) && jobs.pushBack(c));
    CHECK(!jobs.pushFront(b) && !other.pushBack(b) && !other.remove(b));
    CHECK(b.linked() && jobs.contains(b) && !other.contains(b));
    CHECK(order(jobs, {1, 2, 3}) && jobs.front() == &a && jobs.back() == &c);
    CHECK(std::as_const(jobs).front() == &a && std::as_const(jobs).back() == &c);
    CHECK(jobs.remove(b) && !b.linked() && !jobs.remove(b));
    CHECK(jobs.popBack() == &c && jobs.popFront() == &a && jobs.empty());
    CHECK(!a.linked() && !c.linked());
    CHECK(other.pushBack(b));
    other.clear();
    CHECK(!b.linked() && other.empty());
    return true;
}

bool lifetime() {
    Job survivor{1};
    {
        List list;
        CHECK(list.pushBack(survivor));
        {
            Job temporary{2};
            CHECK(list.pushFront(temporary));
        }
        CHECK(order(list, {1}) && list.back() == &survivor);
    }
    CHECK(!survivor.linked());
    mem::IntrusiveList<Service> services;
    Service s;
    CHECK(services.pushBack(s));
    for (auto& service : services)
        ++service.calls;
    CHECK(services.begin()->calls == 1 && services.remove(s));
    return true;
}

bool iterators() {
    List jobs;
    Job a{1}, b{2}, c{3}, d{4};
    CHECK(jobs.pushBack(a) && jobs.pushBack(b) && jobs.pushBack(c) && jobs.pushBack(d));
    CHECK(std::ranges::count_if(jobs, [](const Job& j) { return j.id % 2 == 0; }) == 2);
    auto it = std::ranges::find_if(jobs, [](const Job& j) { return j.id == 2; });
    CHECK(it != jobs.end() && jobs.erase(it)->id == 3 && !b.linked());
    CHECK(jobs.erase(jobs.begin())->id == 3 && !a.linked());
    auto last = jobs.end();
    --last;
    CHECK(jobs.erase(last) == jobs.end() && !d.linked());
    CHECK(order(jobs, {3}) && jobs.begin() == std::as_const(jobs).begin());
    CHECK(jobs.erase(jobs.begin()) == jobs.end() && jobs.empty() && !c.linked());
    return true;
}

bool splice() {
    List left, right;
    Job a{1}, b{2}, c{3}, d{4};
    left.spliceBack(right);
    CHECK(left.empty() && right.empty());
    CHECK(left.pushBack(a) && left.pushBack(b) && right.pushBack(c) && right.pushBack(d));
    auto moved = right.begin();
    left.spliceBack(right);
    CHECK(right.empty() && order(left, {1, 2, 3, 4}) && c.linked());
    CHECK(&*moved == &c && &*++moved == &d && ++moved == left.end());
    left.spliceFront(left);
    left.spliceBack(left);
    left.spliceFront(right);
    CHECK(order(left, {1, 2, 3, 4}));
    CHECK(left.remove(b) && right.pushBack(b));
    left.spliceFront(right);
    CHECK(right.empty() && order(left, {2, 1, 3, 4}));
    right.spliceFront(left);
    CHECK(left.empty() && order(right, {2, 1, 3, 4}));
    return true;
}

bool delivery() {
    List active, done, queued, batch;
    Job a{1}, b{2}, c{3};
    CHECK(active.pushBack(a) && active.pushBack(b) && active.pushBack(c));
    int calls = 0;
    std::as_const(active).forEach([&](const Job& job) {
        ++calls;
        return job.id == 2;
    });
    CHECK(calls == 2);
    bool ok = true;
    active.forEach([&](Job& job) {
        ok = ok && active.remove(job) && (job.id == 2 ? queued.pushFront(job) : done.pushBack(job));
    });
    CHECK(ok && active.empty() && order(done, {1, 3}) && order(queued, {2}));
    batch.spliceBack(done);
    CHECK(done.empty() && a.linked() && c.linked());
    while (auto* job = batch.popFront()) {
        CHECK(!job->linked());
        if (job == &a) {
            CHECK(queued.pushBack(*job));
            CHECK(queued.remove(b) && done.pushBack(b));
        }
    }
    CHECK(order(queued, {1}) && order(done, {2}) && !c.linked());
    return true;
}

int main() {
    return basics() && lifetime() && iterators() && splice() && delivery() ? 0 : 1;
}
