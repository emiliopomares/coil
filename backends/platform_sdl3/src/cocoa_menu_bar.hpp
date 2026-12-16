#pragma once

#include <coil/platform/menu_bar.hpp>

#include <memory>

namespace coil::platform_sdl3 {

/// The macOS menu bar of this process (ADR-0021). Our menus go between the application menu and the
/// Window menu that SDL made, and leave when the object is destroyed. `wake` ends a wait for
/// events. Main thread only; needs SDL's "cocoa" video driver.
[[nodiscard]] std::unique_ptr<platform::MenuBar> createCocoaMenuBar(void (*wake)());

} // namespace coil::platform_sdl3
