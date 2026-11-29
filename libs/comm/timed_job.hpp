/**
 * @file comm/timed_job.hpp
 * @brief comm::TimedJob / TimedJobList — Job плюс один срок ожидания.
 *
 * start и tick базового JobList здесь скрыты: у TimedJob срок ставится только
 * вместе с переходом в Active. Виртуальных методов нет.
 * timeoutMs == 0 — срок не проверяется, таймер при start останавливается.
 */

#pragma once

#include "comm/job.hpp"
#include "ms_timer.hpp"

namespace comm {

class TimedJob : public Job {
private:
    template <typename>
    friend class TimedJobList;

    MISC::MsTimer _timer{};
};

/** JobList, который сам запускает и проверяет таймер задачи. */
template <typename T = TimedJob>
class TimedJobList : public JobList<T> {
    static_assert(std::is_base_of_v<TimedJob, T>, "TimedJobList: T must derive from comm::TimedJob");
    using Base = JobList<T>;

public:
    using typename Base::St;

    explicit TimedJobList(MISC::time_t timeoutMs) noexcept
        : _timeoutMs(timeoutMs)
    {}

    /** Active и срок от @a now. @return false — задача не Queued этого списка. */
    bool start(T& job, MISC::time_t now) noexcept
    {
        if (!Base::start(job)) {
            return false;
        }
        if (_timeoutMs != 0u) {
            timer(job).start(now, _timeoutMs);
        } else {
            timer(job).stop();
        }
        return true;
    }

    /**
     * Итог и остановка таймера. onDone по-прежнему не отсюда.
     * Таймер гасится до возможного уничтожения задачи в последующем deliver.
     */
    bool finish(T& job, St st) noexcept
    {
        if (!Base::finish(job, st)) {
            return false;
        }
        timer(job).stop();
        return true;
    }

    /** Aborted сразу. Таймер остановлен до onDone. */
    bool cancel(T& job) noexcept
    {
        if (!finish(job, St::Aborted)) {
            return false;
        }
        this->deliver();
        return true;
    }

    /** Просроченные Active → Timeout, затем доставка итогов. */
    void tick(MISC::time_t now) noexcept
    {
        expire(now, [&](T& job) { (void)finish(job, St::Timeout); });
        this->deliver();
    }

    /** Сроки Active гасятся до перемещения задач и до onDone. */
    void abortAll() noexcept
    {
        this->forEachActive([&](T& job) { timer(job).stop(); });
        Base::abortAll();
    }

protected:
    /** Для каждой просроченной Active — fn(T&). При timeoutMs == 0 список не обходится. */
    template <typename Fn>
    void expire(MISC::time_t now, Fn&& fn) noexcept
    {
        if (_timeoutMs == 0u) {
            return;
        }
        this->forEachActive([&](T& job) {
            if (timer(job).timedOut(now)) {
                fn(job);
            }
        });
    }

    /** Active → голова очереди, таймер остановлен только если переход состоялся. */
    void requeue(T& job) noexcept
    {
        const bool wasActive = job.status() == St::Active;
        Base::requeue(job);
        if (wasActive && job.status() == St::Queued) {
            timer(job).stop();
        }
    }

private:
    [[nodiscard]] static MISC::MsTimer& timer(T& job) noexcept
    {
        return static_cast<TimedJob&>(job)._timer;
    }

    const MISC::time_t _timeoutMs;
};

static_assert(!std::is_polymorphic<TimedJob>::value, "TimedJob");

} // namespace comm
