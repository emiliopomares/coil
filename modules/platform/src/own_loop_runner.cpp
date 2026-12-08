#include <coil/foundation/error.hpp>
#include <coil/platform/app_runner.hpp>

namespace coil::platform {

Expected<void> OwnLoopRunner::run(AppDelegate& delegate) {
    // Red stub (SPEC-0046): drives nothing.
    static_cast<void>(delegate);
    static_cast<void>(m_windows);
    static_cast<void>(m_running);
    return {};
}

} // namespace coil::platform
