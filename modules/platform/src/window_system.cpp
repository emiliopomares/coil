#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>

namespace coil::platform {

WindowSystem::~WindowSystem() = default;

Expected<void> WindowSystem::setCursor(WindowId /*id*/, CursorShape /*shape*/) {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no mouse cursor");
}

} // namespace coil::platform
