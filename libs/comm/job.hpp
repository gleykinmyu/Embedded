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
 *   - submit, start, finish, cancel, requeue и abortAll не вызывают onDone;
 *   - итог попадает в _done и доставляется только tick();
 *   - перед onDone задача уже свободна: её можно поставить снова или уничтожить;
 *   - результат, созданный внутри onDone, ждёт следующего tick.
 *
 * Публично: submit, cancel, empty, tick, abortAll. Они проверяют аргумент и в Release.
 * Защищённо, для исполнителя этой задачи: nextQueued, start, finish, requeue.
 * start / finish / requeue ничего не возвращают и в Release идут за O(1).
 * Их предусловие — задача этого списка в нужном статусе. Нарушение ловит assert.
 * cancel проверяет принадлежность всегда и кладёт Aborted в _done.
 *
 * Исполнитель:
 *   if (T* j = nextQueued()) { start(*j); }
 *   по итогу:  finish(*j, Ok / Failed / Timeout / Aborted)
 *   tick:      tick()       // доставка уже зафиксированных итогов
 */

#pragma once

#include <cassert>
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
        Job& b = base(job);
        if (b.isBusy()) {
            return false;
        }
        _queued.pushBack(job);
        b._status = St::Queued;
        return true;
    }

    /** Нет задач в _queued и _active. Задачи в _done на результат не влияют. */
    [[nodiscard]] bool empty() const noexcept
    {
        return _queued.empty() && _active.empty();
    }

    /**
     * Queued или Active этого списка → Aborted в _done.
     * onDone не вызывается. @return false — не в работе или чужая.
     */
    bool cancel(T& job) noexcept
    {
        switch (job.status()) {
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
        finish(job, St::Aborted);
        return true;
    }

    /**
     * Снимок _done и onDone. Активные задачи не обходит.
     * Поставленное из onDone ждёт следующего tick.
     * Отдельный список, а не указатель на хвост: onDone может уничтожить задачу
     * и вызвать вложенный tick.
     */
    void tick() noexcept
    {
        mem::List<T> batch;
        batch.takeAll(_done);
        while (T* job = batch.popFront()) {
            if (job->owner != nullptr) {
                job->owner->onDone(*job);
            }
        }
    }

    /** Всем в _queued и _active — Aborted в _done. Уже готовые итоги сохраняются. */
    void abortAll() noexcept
    {
        while (T* job = _queued.popFront()) {
            base(*job)._status = St::Aborted;
            _done.pushBack(*job);
        }
        while (T* job = _active.popFront()) {
            base(*job)._status = St::Aborted;
            _done.pushBack(*job);
        }
    }

protected:
    /** Первая ждущая исполнения; нет — nullptr. */
    [[nodiscard]] T* nextQueued() noexcept { return _queued.front(); }

    /**
     * Queued этого списка → Active, O(1).
     * Предусловие: статус Queued и задача в _queued. В Release не проверяется.
     */
    void start(T& job) noexcept
    {
        Job& b = base(job);
        assert(b._status == St::Queued);
        assert(_queued.contains(job));
        b.unlink();
        b._status = St::Active;
        _active.pushBack(job);
    }

    /**
     * Итог Ok / Failed / Timeout / Aborted, O(1). onDone не вызывается.
     * Предусловие: терминальный статус и задача в _queued или _active.
     * В Release не проверяется.
     */
    void finish(T& job, St st) noexcept
    {
        Job& b = base(job);
        assert(st >= St::Ok && st <= St::Aborted);
        assert((b._status == St::Queued && _queued.contains(job)) ||
               (b._status == St::Active && _active.contains(job)));
        b.unlink();
        b._status = st;
        _done.pushBack(job);
    }

    /**
     * Active этого списка → голова _queued, O(1).
     * Предусловие: статус Active и задача в _active. В Release не проверяется.
     */
    void requeue(T& job) noexcept
    {
        Job& b = base(job);
        assert(b._status == St::Active);
        assert(_active.contains(job));
        b.unlink();
        b._status = St::Queued;
        _queued.pushFront(job);
    }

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

    /** Обход Queued. Текущий элемент можно снять внутри @a fn. */
    template <typename Fn>
    void forEachQueued(Fn&& fn) noexcept
    {
        _queued.forEach(fn);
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
