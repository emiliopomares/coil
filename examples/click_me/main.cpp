#include "click_me.hpp"

#include <coil/foundation/error.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <cstdio>
#include <iostream>
#include <string_view>

namespace {

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "click_me: <Code>[: <message>]" to stderr. Cannot throw, so nothing escapes main.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("click_me: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

} // namespace

/// Composition root (ADR-0004): the only place that chooses SDL3, FreeType and the software
/// renderer.
int main() {
    auto windows = coil::platform_sdl3::createSdlWindowSystem();
    if (!windows) {
        reportError(windows.error());
        return 1;
    }
    auto input = coil::platform_sdl3::inputSourceOf(**windows);
    if (!input) {
        reportError(input.error());
        return 1;
    }
    auto text = coil::text_freetype::createFreeTypeTextEngine();
    if (!text) {
        reportError(text.error());
        return 1;
    }
    auto font = (*text)->loadFont(coil::text_freetype::defaultFontData());
    if (!font) {
        reportError(font.error());
        return 1;
    }
    coil::render_software::SoftwareRenderBackend renderer{**text};
    const coil::platform::SystemClock clock;
    return click_me::runClickMe(**windows, input->get(), renderer, **text, *font, clock, std::cout);
}
