/**
 * @file comm/iservice.hpp
 * @brief comm::IService / ServiceManager — периодическое обслуживание служб.
 *
 * Список интрузивный. Служба регистрируется в конструкторе и снимается
 * деструктором узла списка. ServiceManager обязан жить дольше служб.
 * pushBack не сообщает об ошибке: повторная регистрация нарушает предусловие
 * и ловится assert. Отдельного признака сбоя регистрации нет.
 *
 * tick обходит только запущенные службы и передаёт им одно и то же время.
 * Список не доставляет входящие кадры и не заменяет статическую композицию.
 */

#pragma once

#include "mem/list.hpp"
#include "ms_timer.hpp"

namespace comm {

class ServiceManager;

class IService : private mem::ListNode {
    friend class mem::List<IService>;
    friend class ServiceManager;

public:
    virtual ~IService() = default;

    virtual void tick(MISC::time_t now) noexcept = 0;
    virtual const char* name() const noexcept { return "service"; }

    virtual void start() noexcept { _running = true; }
    virtual void stop() noexcept { _running = false; }
    [[nodiscard]] bool isRunning() const noexcept { return _running; }

protected:
    explicit IService(ServiceManager* mgr) noexcept;
    IService(const IService&) = delete;
    IService& operator=(const IService&) = delete;

private:
    bool _running = false;
};

class ServiceManager {
public:
    ServiceManager() = default;

    ServiceManager(const ServiceManager&) = delete;
    ServiceManager& operator=(const ServiceManager&) = delete;

    /** Предусловие: служба ещё не состоит в списке. */
    void attach(IService& service) noexcept { _list.pushBack(service); }

    /** Один момент времени на все запущенные службы. Остановленные пропускаются. */
    void tick(MISC::time_t now) noexcept
    {
        _list.forEach([&](IService& service) {
            if (service.isRunning()) {
                service.tick(now);
            }
        });
    }

private:
    mem::List<IService> _list;
};

inline IService::IService(ServiceManager* mgr) noexcept
{
    if (mgr != nullptr) {
        mgr->attach(*this);
    }
}

} // namespace comm
