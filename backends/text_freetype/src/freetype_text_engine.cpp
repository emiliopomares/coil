#include <coil/foundation/error.hpp>
#include <coil/render/text.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace coil::text_freetype {

// Red-phase stub (SPEC-0032): compiles, returns neutral values.

struct FreeTypeTextEngine::Impl {
    int unused = 0;
};

FreeTypeTextEngine::FreeTypeTextEngine(Key /*key*/, std::unique_ptr<Impl> impl)
    : m_impl(std::move(impl)) {}

FreeTypeTextEngine::~FreeTypeTextEngine() = default;

Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine() {
    return std::make_unique<FreeTypeTextEngine>(FreeTypeTextEngine::Key{},
                                                std::make_unique<FreeTypeTextEngine::Impl>());
}

Expected<render::FontId> FreeTypeTextEngine::loadFont(std::span<const std::byte> /*data*/) {
    return render::FontId{static_cast<std::uint64_t>(m_impl->unused)};
}

Expected<render::FontMetrics> FreeTypeTextEngine::metrics(render::FontId /*font*/,
                                                          float /*size*/) const {
    return render::FontMetrics{.ascent = static_cast<float>(m_impl->unused)};
}

Expected<render::ShapedRun> FreeTypeTextEngine::shape(render::FontId /*font*/, float /*size*/,
                                                      std::string_view /*utf8*/) const {
    return render::ShapedRun{
        .font = {}, .size = static_cast<float>(m_impl->unused), .glyphs = {}, .advance = 0.0F};
}

Expected<render::GlyphBitmap> FreeTypeTextEngine::rasterize(render::FontId /*font*/,
                                                            render::GlyphId /*glyph*/,
                                                            float /*pixelSize*/) const {
    return render::GlyphBitmap{.width = static_cast<std::uint32_t>(m_impl->unused)};
}

std::span<const std::byte> defaultFontData() noexcept {
    return {};
}

std::string_view defaultFontLicense() noexcept {
    return {};
}

} // namespace coil::text_freetype
