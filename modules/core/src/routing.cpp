#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>

namespace coil::core {

// Red stub (SPEC-0041): delivers nothing.
Reply IntentRouter::route(const Intent& /*intent*/) {
    static_cast<void>(m_context);
    return Reply::unhandled();
}

} // namespace coil::core
