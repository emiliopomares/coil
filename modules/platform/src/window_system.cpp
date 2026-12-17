#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>

namespace coil::platform {

WindowSystem::~WindowSystem() = default;

Expected<void> WindowSystem::setCursor(WindowId /*id*/, CursorShape /*shape*/) {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no mouse cursor");
}

Expected<ScreenPoint> WindowSystem::position(WindowId /*id*/) const {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no desktop positions");
}

Expected<void> WindowSystem::setPosition(WindowId /*id*/, ScreenPoint /*point*/) {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no desktop positions");
}

Expected<void> WindowSystem::setTextInputArea(WindowId /*id*/, Rect /*area*/) {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no input methods");
}

Expected<void> WindowSystem::cancelComposition(WindowId /*id*/) {
    return makeUnexpected(ErrorCode::Unavailable, "this window system has no input methods");
}

void WindowSystem::wake() noexcept {}

} // namespace coil::platform
