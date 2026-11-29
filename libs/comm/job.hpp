/**
 * @file comm/job.hpp
 * @brief comm::Job / IJobOwner / JobList<T> — жизненный цикл асинхронной операции.
 *
 * Срок, номер транзакции и повторы здесь не живут.
 * Задача принадлежит вызывающему. Исполнитель только связывает её в свой JobList.
 * Уничтожение занятой задачи снимает узел и не вызывает onDone.
 *
 * Списки: _queued (ждут старта) → _active (ждут итога) → _done (ждут onDone).
 *
 * Правила:
 *   - submit занятой задачи → false, задача не трогается, onDone не будет;
 *   - пока isBusy — поля задачи не менять;
 *   - onDone — из tick() / cancel() / abortAll(), никогда из submit / finish;
 *   - перед onDone задача уже свободна: из onDone её можно поставить снова или уничтожить;
 *   - cancel / abortAll доставляют onDone сразу.
 *
 * Исполнитель:
 *   if (T* j = jobs.nextQueued()) { jobs.start(*j); }
 *   по итогу:  jobs.finish(*j, Ok / Failed / Timeout)
 *   tick:      jobs.tick()       // доставка уже зафиксированных итогов
 */

#pragma once

#include <cstdint>
#include <type_traits>

#include "mem/list.hpp"

namespace comm {

class Job;

/** Получатель итога задачи. */
class IJobOwner {
public:
    virtual void onDone(Job& job) noexcept = 0;

protected:
    IJobOwner() = default;
    ~IJobOwner() = default;
};

class Job : public mem::ListNode {
public:
    enum class Status : uint8_t {
        Idle = 0, ///< ни разу не ставилась
        Queued,   ///< ждёт исполнения
        Active,   ///< исполняется, ждём итога
        Ok,
        Failed,   ///< исполнитель отказал
        Timeout,  ///< итога не дождались
        Aborted,  ///< cancel / abortAll
    };

    /** nullptr — итог только опросом status(). */
    IJobOwner* owner = nullptr;

    [[nodiscard]] Status status() const noexcept { return _status; }
    /** В очереди, исполняется или ждёт onDone. */
    [[nodiscard]] bool isBusy() const noexcept { return linked(); }
    [[nodiscard]] bool isOk() const noexcept { return _status == Status::Ok; }

private:
    template <typename>
    friend class JobList;

    Status _status = Status::Idle;
};

/** Три списка задач. Время сюда не входит. @a T — Job или наследник. */
template <typename T = Job>
class JobList {
    static_assert(std::is_base_of_v<Job, T>, "JobList: T must derive from comm::Job");

public:
    using St = Job::Status;

    JobList() = default;

    /** Queued в конец. @return false — задача занята, состояние не меняется. */
    [[nodiscard]] bool submit(T& job) noexcept
    {
        if (job.isBusy()) {
            return false;
        }
        if (!_queued.pushBack(job)) {
            return false;
        }
        base(job)._status = St::Queued;
        return true;
    }

    /** Нет задач в _queued и _active. Задачи в _done на результат не влияют. */
    [[nodiscard]] bool empty() const noexcept
    {
        return _queued.empty() && _active.empty();
    }

    /** Первая ждущая исполнения; нет — nullptr. */
    [[nodiscard]] T* nextQueued() noexcept { return _queued.front(); }

    /** Queued этого списка → Active. @return false — не наша Queued. */
    bool start(T& job) noexcept
    {
        Job& b = base(job);
        if (b._status != St::Queued || !_queued.contains(job)) {
            return false;
        }
        b.unlink();
        b._status = St::Active;
        (void)_active.pushBack(job);
        return true;
    }

    /**
     * Итог: снять из _queued или _active этого списка.
     * onDone — на tick, не отсюда. @return false — чужая, не в работе или st не итог.
     */
    bool finish(T& job, St st) noexcept
    {
        if (st < St::Ok || st > St::Aborted) {
            return false;
        }
        Job& b = base(job);
        switch (b._status) {
        case St::Queued:
            if (!_queued.contains(job)) {
                return false;
            }
            break;
        case St::Active:
            if (!_active.contains(job)) {
                return false;
            }
            break;
        default:
            return false;
        }
        b.unlink();
        b._status = st;
        (void)_done.pushBack(job);
        return true;
    }

    /**
     * Queued или Active этого списка → Aborted, onDone сразу.
     * @return false — не в работе или чужая.
     */
    bool cancel(T& job) noexcept
    {
        if (!finish(job, St::Aborted)) {
            return false;
        }
        deliver();
        return true;
    }

    /** Доставить уже зафиксированные итоги. Активные задачи не обходит. */
    void tick() noexcept { deliver(); }

    /** Всем в _queued и _active — Aborted; onDone сразу, вместе с уже завершёнными. */
    void abortAll() noexcept
    {
        while (T* job = _queued.popFront()) {
            base(*job)._status = St::Aborted;
            (void)_done.pushBack(*job);
        }
        while (T* job = _active.popFront()) {
            base(*job)._status = St::Aborted;
            (void)_done.pushBack(*job);
        }
        deliver();
    }

protected:
    /** Первая Active, для которой @a pred(const T&) == true. */
    template <typename Pred>
    [[nodiscard]] T* findActive(Pred&& pred) noexcept
    {
        T* found = nullptr;
        forEachActive([&](T& job) {
            if (!pred(static_cast<const T&>(job))) {
                return false;
            }
            found = &job;
            return true;
        });
        return found;
    }

    /** Первая Queued, для которой @a pred(const T&) == true. */
    template <typename Pred>
    [[nodiscard]] T* findQueued(Pred&& pred) noexcept
    {
        T* found = nullptr;
        _queued.forEach([&](T& job) {
            if (!pred(static_cast<const T&>(job))) {
                return false;
            }
            found = &job;
            return true;
        });
        return found;
    }

    /** Обход Active. Текущий элемент можно снять внутри @a fn. */
    template <typename Fn>
    void forEachActive(Fn&& fn) noexcept
    {
        _active.forEach(fn);
    }

    /**
     * Active этого списка → голова _queued.
     * Принадлежность проверяется: unlink чужой задачи снял бы её из другого списка.
     */
    void requeue(T& job) noexcept
    {
        Job& b = base(job);
        if (b._status != St::Active || !_active.contains(job)) {
            return;
        }
        b.unlink();
        b._status = St::Queued;
        (void)_queued.pushFront(job);
    }

    /**
     * Снимок _done. Поставленное из onDone ждёт следующего deliver.
     * Отдельный список, а не указатель на хвост: onDone может уничтожить задачу
     * и вызвать вложенный deliver.
     */
    void deliver() noexcept
    {
        mem::List<T> batch;
        (void)batch.takeAll(_done);
        while (T* job = batch.popFront()) {
            if (job->owner != nullptr) {
                job->owner->onDone(*job);
            }
        }
    }

private:
    [[nodiscard]] static Job& base(T& job) noexcept { return job; }

    mem::List<T> _queued;
    mem::List<T> _active;
    mem::List<T> _done;
};

static_assert(!std::is_polymorphic<Job>::value, "Job");
static_assert(sizeof(JobList<Job>) == 3u * sizeof(mem::List<Job>), "JobList is three lists");

} // namespace comm
