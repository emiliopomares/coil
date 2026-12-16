#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>

#include <string>
#include <string_view>

namespace coil::platform_sdl3 {

/// The desktop's clipboard through SDL, whose video subsystem must be running.
class SdlClipboard final : public platform::Clipboard {
public:
    [[nodiscard]] Expected<std::string> text() override;
    [[nodiscard]] Expected<void> setText(std::string_view text) override;
};

} // namespace coil::platform_sdl3
