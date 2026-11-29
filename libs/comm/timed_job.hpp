/**
 * @file comm/timed_job.hpp
 * @brief comm::TimedJob / TimedJobList — Job плюс один срок ожидания.
 *
 * Таймер имеет смысл только в Active. В остальных состояниях он не читается.
 * Каждый start ставит срок заново. finish, cancel, requeue и abortAll — базовые:
 * они таймер не останавливают и onDone не вызывают.
 *
 * У всех задач списка один timeoutMs. start добавляет задачу в хвост _active,
 * поэтому порядок запуска совпадает с порядком дедлайнов. Удаление задачи
 * этот порядок не ломает. Повтор после requeue получает новый срок в хвосте.
 *
 * expire останавливается на первой непросроченной задаче: O(min(N, K + 1)).
 * Это верно, пока время запуска монотонно с учётом переполнения uint32,
 * дедлайны не продлеваются по одной задаче, соблюдён полукольцевой контракт
 * MsTimer и обслуживание не пропускает окно больше половины кольца.
 * timeoutMs == 0 — срок не проверяется.
 *
 * start(T&, time) скрывает start без времени. Исполнитель вызывает именно его.
 */

#pragma once

#include <type_traits>

#include "comm/job.hpp"
#include "ms_timer.hpp"

namespace comm {

class TimedJob : public Job {
private:
    template <typename>
    friend class TimedJobList;

    MISC::MsTimer _timer{};
};

/** JobList с одним сроком на все Active-задачи. */
template <typename T = TimedJob>
class TimedJobList : public JobList<T> {
    static_assert(std::is_base_of_v<TimedJob, T>, "TimedJobList: T must derive from comm::TimedJob");
    using Base = JobList<T>;

public:
    using typename Base::St;

    explicit TimedJobList(MISC::time_t timeoutMs) noexcept
        : _timeoutMs(timeoutMs)
    {}

    /** Просроченный префикс Active → Timeout, затем доставка итогов. */
    void tick(MISC::time_t now) noexcept
    {
        expire(now, [&](T& job) { this->finish(job, St::Timeout); });
        JobList<T>::tick();
    }

protected:
    /** Queued → Active и новый срок от @a now. Предусловие — у Base::start. */
    void start(T& job, MISC::time_t now) noexcept
    {
        Base::start(job);
        if (_timeoutMs != 0u) {
            timer(job).start(now, _timeoutMs);
        } else {
            timer(job).stop();
        }
    }

    /**
     * Просроченный префикс Active. fn(T&) завершает текущую задачу или возвращает
     * её в _queued и не меняет остальные элементы обхода. Callback пользователя нет.
     */
    template <typename Fn>
    void expire(MISC::time_t now, Fn&& fn) noexcept
    {
        if (_timeoutMs == 0u) {
            return;
        }
        this->forEachActive([&](T& job) {
            if (!timer(job).timedOut(now)) {
                return true;
            }
            fn(job);
            return false;
        });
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
