/**
 * @file comm/job_net.hpp
 * @brief comm::JobNet / JobListNet — номер транзакции и повторы по таймауту.
 *
 * Протокол:
 *   постановка: job.txn = nextTxn++; jobs.submit(job)
 *   writeTx:    if (JobNet* j = jobs.nextQueued()) → кадр с j->txn
 *   onTxDone:   jobs.start(*j, now)
 *   onPacket:   if (JobNet* j = jobs.findTxn(txn)) jobs.finish(*j, Ok / Failed)
 *   tick:       jobs.tick(now)   // таймаут → повтор или Timeout, затем onDone
 *
 * attempts = 1 + retries и не превышает 254.
 * retries больше 253 отклоняется до submit и задачу не меняет.
 */

#pragma once

#include <cstdint>

#include "comm/timed_job.hpp"

namespace comm {

class JobNet : public TimedJob {
public:
    /** Повторов после первой попытки. Допустимо 0…253. */
    uint8_t retries = 0;
    /** txn запуска, общий для всех попыток. Задаёт вызывающий до submit. */
    uint8_t txn = 0;

    /** Отправок в текущем запуске. */
    [[nodiscard]] uint8_t attempts() const noexcept { return _attempts; }

private:
    template <typename>
    friend class JobListNet;

    uint8_t _attempts = 0;
};

/** TimedJobList + txn + повторы. @a T — JobNet или наследник. */
template <typename T = JobNet>
class JobListNet : public TimedJobList<T> {
    static_assert(std::is_base_of_v<JobNet, T>, "JobListNet: T must derive from comm::JobNet");
    using Base = TimedJobList<T>;

public:
    using typename Base::St;
    using Base::Base;

    static constexpr uint8_t kMaxAttempts = 254;
    static constexpr uint8_t kMaxRetries = 253;

    /**
     * Queued в конец, счётчик попыток с нуля.
     * @return false — retries больше kMaxRetries или задача занята.
     */
    [[nodiscard]] bool submit(T& job) noexcept
    {
        if (job.retries > kMaxRetries) {
            return false;
        }
        if (!Base::submit(job)) {
            return false;
        }
        net(job)._attempts = 0;
        return true;
    }

    /** Кадр ушёл: Active, срок, ++attempts. Счётчик не переполняется. */
    bool start(T& job, MISC::time_t now) noexcept
    {
        if (!Base::start(job, now)) {
            return false;
        }
        if (net(job)._attempts < kMaxAttempts) {
            ++net(job)._attempts;
        }
        return true;
    }

    /** Active с этим txn; нет — nullptr. */
    [[nodiscard]] T* findTxn(uint8_t txn) noexcept
    {
        return Base::findActive([txn](const T& job) { return job.txn == txn; });
    }

    /** Active или Queued с этим txn. */
    [[nodiscard]] T* findTxnBusy(uint8_t txn) noexcept
    {
        if (T* job = findTxn(txn)) {
            return job;
        }
        return Base::findQueued([txn](const T& job) { return job.txn == txn; });
    }

    /** Просроченные Active → повтор или Timeout, затем onDone. */
    void tick(MISC::time_t now) noexcept
    {
        Base::expire(now, [&](T& job) {
            if (net(job)._attempts <= job.retries) {
                Base::requeue(job);
            } else {
                (void)Base::finish(job, St::Timeout);
            }
        });
        Base::deliver();
    }

private:
    [[nodiscard]] static JobNet& net(T& job) noexcept { return job; }
};

static_assert(!std::is_polymorphic<JobNet>::value, "JobNet");
static_assert(JobListNet<>::kMaxAttempts == 254u, "attempts");
static_assert(JobListNet<>::kMaxRetries == 253u, "retries");

} // namespace comm
