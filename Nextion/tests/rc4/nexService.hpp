#pragma once

#include "nexEvent.hpp"
#include "service/nexServiceSession.hpp"
#include "service/nexTftUpload.hpp"

namespace nex {

template<class Base>
class ServiceApp : public Base {
public:
    using Base::Base;
    using Base::cancelService;
    using Base::resumeServicesAfterSync;

protected:
    detail::ServiceHooks* serviceHooks() noexcept override { return &service_; }

private:
    detail::ServiceSession service_;
};

} // namespace nex
