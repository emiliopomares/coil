#include "sdl_clipboard.hpp"

#include <coil/foundation/error.hpp>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>

#include <format>
#include <memory>
#include <string>
#include <string_view>

namespace coil::platform_sdl3 {

Expected<std::string> SdlClipboard::text() {
    if (!SDL_HasClipboardText()) {
        return std::string{};
    }
    const std::unique_ptr<char, decltype(&SDL_free)> text{SDL_GetClipboardText(), &SDL_free};
    if (text == nullptr) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("SDL_GetClipboardText failed: {}", SDL_GetError()));
    }
    return std::string{text.get()};
}

Expected<void> SdlClipboard::setText(std::string_view text) {
    if (!SDL_SetClipboardText(std::string{text}.c_str())) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("SDL_SetClipboardText failed: {}", SDL_GetError()));
    }
    return {};
}

} // namespace coil::platform_sdl3
