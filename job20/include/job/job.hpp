#pragma once
#include <cstdlib>
#include <etl/delegate.h>
#include <type_traits>
#include <utility>

namespace job {
class IJob;
class IJobQueue {
public:
    [[nodiscard]] virtual bool tryPush(IJob&) = 0;
    IJobQueue(const IJobQueue&) = delete;
    IJobQueue& operator=(const IJobQueue&) = delete;

protected:
    IJobQueue() = default;
    ~IJobQueue() = default;
};

// For completions, Required must cover all jobs that can return before the
// owner drains this queue, across all producers. See job20/README.md.
template<template<class, std::size_t> class Queue, std::size_t N, std::size_t Required = 1>
class Adapter final : public IJobQueue {
    static_assert(Required > 0 && N >= Required);
    Queue<IJob*, N>& _queue;

public:
    explicit Adapter(Queue<IJob*, N>& q) : _queue(q) {}
    bool tryPush(IJob& j) override { return _queue.push(&j); }
};

class IJob {
    IJobQueue &_executor, &_completed;
    bool _busy = false;
    virtual void execute() = 0;
    virtual void onCompleted() = 0;

protected:
    IJob(IJobQueue& e, IJobQueue& c) : _executor(e), _completed(c) {}
    ~IJob() = default;

public:
    IJob(const IJob&) = delete;
    IJob& operator=(const IJob&) = delete;
    // The owner serializes busy(), submit() and finish() for this job.
    [[nodiscard]] bool busy() const { return _busy; }
    [[nodiscard]] bool submit() {
        if (_busy)
            return false;
        _busy = true;
        if (_executor.tryPush(*this))
            return true;
        _busy = false;
        return false;
    }
    // Worker only, once per accepted job. Losing a completion is fatal.
    void run() {
        execute();
        if (!_completed.tryPush(*this))
            std::abort();
    }
    // Owner only, after dequeue. The job stays busy throughout the callback.
    void finish() {
        onCompleted();
        _busy = false;
    }
};

template<class Operation>
class Job final : public IJob {
public:
    using Result = decltype(std::declval<const Operation&>().execute());
    static_assert(std::is_object_v<Result> && std::is_default_constructible_v<Result> &&
                  std::is_assignable_v<Result&, Result>);
    using Callback = etl::delegate<void(const Result&)>;
    // The operation and delegate target must outlive all outstanding work.
    Job(const Operation& op, IJobQueue& e, IJobQueue& c, Callback cb)
        : IJob(e, c), _operation(op), _callback(cb) {
        if (!_callback.is_valid())
            std::abort();
    }
    Job(const Operation&&, IJobQueue&, IJobQueue&, Callback) = delete;

private:
    void execute() override { _result = _operation.execute(); }
    void onCompleted() override { _callback(_result); }
    const Operation& _operation;
    Result _result{};
    Callback _callback;
};
} // namespace job
