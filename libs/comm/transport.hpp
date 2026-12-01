/**
 * @file comm/transport.hpp
 * @brief comm::Transport — исполнитель физических TxJob.
 *
 * Private-наследник JobList<TxJob>: start, finish и nextQueued доступны
 * исполнителю и не видны снаружи. Собственных полей два: одноразовое
 * разрешение _granted и FlagGuard _servicing. Повторный вход держит
 * std::lock_guard. Это не межпоточная блокировка.
 *
 * Оборудование принадлежит Derived: открытие, закрытие и остановка.
 * Общий слой не вызывает shutdown и не хранит открытость.
 *
 * Успешный transmit расходует разрешение и не завершает задачу:
 * итог приходит из pollTx как Job::Status. Неуспешный transmit разрешение
 * сохраняет до выхода из onTxReady. После onTxReady без send задача — Failed.
 * Готовность оборудования проверяет transmit, не send.
 *
 * cancelTx снимает только Queued. onTxDone приходит на следующем tick,
 * не из cancelTx. Active, в том числе задача внутри onTxReady, не отменяется.
 *
 * Порядок tick:
 *   1. onTick(now) и serviceTxDone() — итоги уже принятых передач.
 *   2. onTxDone этих завершений — до приёма.
 *   3. receive() — можно ли принимать, решает Derived.
 *   4. serviceTxReady() — новые передачи в пределах txSpace().
 *   5. onTxDone задач, завершённых на этом шаге без передачи.
 * txSpace() == 0 означает, что новых передач нет: порт закрыт или ресурс занят.
 * Накопленные итоги tick доставляет и в этом случае.
 * Повторный вход в tick ничего не делает.
 *
 * abort забирает готовые физические итоги, остальным задачам ставит Aborted
 * и тем же захватом доставляет onTxDone. Отдельной доставки больше нет.
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <mutex>
#include <type_traits>
#include <utility>

#include "comm/flag_guard.hpp"
#include "comm/tx_job.hpp"
#include "ms_timer.hpp"

namespace comm {

/** true, если Upper::onReceive принимает Reader и момент tick. */
template <typename Upper, typename Reader>
struct RxAcceptsTime {
    template <typename U>
    static auto probe(int)
        -> decltype(std::declval<U&>().onReceive(std::declval<Reader&>(), MISC::time_t{}), std::true_type{});

    template <typename>
    static auto probe(...) -> std::false_type;

    static constexpr bool value = decltype(probe<Upper>(0))::value;
};

template <typename Derived>
class Transport : private JobList<TxJob> {
public:
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    [[nodiscard]] bool requestTx(TxJob& job) noexcept
    {
        if (!self().isOpen()) {
            return false;
        }
        return this->submit(job);
    }

    /** Только Queued этого транспорта. onTxDone не вызывается. */
    bool cancelTx(TxJob& job) noexcept
    {
        if (job.status() != Job::Status::Queued) {
            return false;
        }
        return this->cancel(job);
    }

    /**
     * Один кадр в рамках текущего разрешения этой же задачи.
     * @return false — нет разрешения или transmit не принял кадр.
     */
    template <typename Frame>
    bool send(TxJob& job, const Frame& frame)
    {
        if (_granted != &job) {
            return false;
        }
        if (!self().transmit(job, frame)) {
            return false;
        }
        _granted = nullptr;
        return true;
    }

    /**
     * Один проход обслуживания. Верхний уровень — аргумент, транспорт его не хранит.
     * @a Upper предоставляет onReceive(Reader&) либо onReceive(Reader&, time).
     * Второй аргумент — now этого tick. Старый обработчик с одним аргументом остаётся.
     * Закрытое оборудование не останавливает доставку уже лежащих в _done итогов.
     */
    template <typename Upper>
    void tick(Upper& upper, MISC::time_t now)
    {
        if (_servicing.locked()) {
            return;
        }
        std::lock_guard<FlagGuard> guard(_servicing);
        self().onTick(now);
        serviceTxDone();
        JobList<TxJob>::tick();
        self().receive([&](auto& reader) { deliverRx(upper, reader, now); });
        serviceTxReady();
        JobList<TxJob>::tick();
    }

protected:
    Transport() = default;
    ~Transport() = default;

    template <typename Upper, typename Reader>
    static void deliverRx(Upper& upper, Reader& reader, MISC::time_t now)
    {
        if constexpr (RxAcceptsTime<Upper, Reader>::value) {
            upper.onReceive(reader, now);
        } else {
            upper.onReceive(reader);
        }
    }

    [[nodiscard]] Derived& self() noexcept { return static_cast<Derived&>(*this); }
    [[nodiscard]] const Derived& self() const noexcept { return static_cast<const Derived&>(*this); }

    /** Идёт tick, abort или пользовательский callback. */
    [[nodiscard]] bool isServicing() const noexcept { return _servicing.locked(); }

    /**
     * Закончить обслуживание задач и доставить терминальные итоги.
     * Предусловие: обслуживание не идёт, разрешения нет, isOpen() == false,
     * оборудование остановлено и новые задачи не принимаются.
     * После pollTx слоты не держат TxJob. Владельцы живы до возврата.
     * Повторное открытие и уничтожение транспорта из callback запрещены.
     */
    void abort() noexcept
    {
        assert(!_servicing.locked());
        assert(_granted == nullptr);
        assert(!self().isOpen());
        std::lock_guard<FlagGuard> guard(_servicing);
        serviceTxDone();
        this->abortAll();
        JobList<TxJob>::tick();
    }

private:
    /** pollTx → finish. Callback ещё не вызывается. */
    void serviceTxDone() noexcept
    {
        TxJob* job = nullptr;
        Job::Status result{};
        while (self().pollTx(job, result)) {
            assert(job != nullptr);
            assert(job->status() == Job::Status::Active);
            this->finish(*job, result);
        }
    }

    /** nextQueued → start → onTxReady. Кадр без send завершается Failed. */
    void serviceTxReady()
    {
        auto budget = self().txSpace();
        while (budget != 0u) {
            --budget;
            if (self().txSpace() == 0u) {
                break;
            }
            auto* job = this->nextQueued();
            if (job == nullptr) {
                break;
            }
            this->start(*job);
            _granted = job;
            job->txOwner().onTxReady(*job);
            assert(job->status() == Job::Status::Active);
            if (_granted != nullptr) {
                _granted = nullptr;
                this->finish(*job, Job::Status::Failed);
            }
        }
    }

    TxJob* _granted = nullptr;
    FlagGuard _servicing;
};

} // namespace comm
