#pragma once

#include "nexRequestSession.hpp"
#include "../comp/nexAppUI.hpp"

namespace nex {

template<class Base>
class RequestApp : public Base {
public:
    using Base::Base;
    using Base::resumeReadsAfterSync;

    /** Запросить значение. true означает принятие в очередь. */
    template<class Attr>
    [[nodiscard]] auto requestRead(const Attr& attr) noexcept -> decltype((void)attr.readRequest(), bool{}) {
        return this->requestAttribute(attr.readRequest());
    }

protected:
    [[nodiscard]] detail::RequestHooks* requestHooks() noexcept override { return &requests_; }

private:
    detail::RequestSession requests_;
};

using FullApplication = RequestApp<Application>;

template<uint8_t Pages = kDefaultMaxPages>
using FullUI = RequestApp<AppUI<Pages>>;

} // namespace nex
