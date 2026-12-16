#pragma once

#include <coil/render/color.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <map>
#include <string>
#include <string_view>

namespace material_editor {

/// The editor's colours: the Coil editor palette (the coil skill).
namespace theme {
using coil::render::Color;
inline constexpr Color kCanvas = Color::fromHex(0x15151AFFU);
inline constexpr Color kGridLine = Color::fromHex(0x1D1D24FFU);
inline constexpr Color kPanel = Color::fromHex(0x1E1E24FFU);
inline constexpr Color kStatusBar = Color::fromHex(0x17171CFFU);
inline constexpr Color kNodeBody = Color::fromHex(0x2A2A33FFU);
inline constexpr Color kField = Color::fromHex(0x1B1B21FFU); ///< Behind sliders and previews.
inline constexpr Color kFieldFill = Color::fromHex(0x3D5A80FFU);
inline constexpr Color kHover = Color::fromHex(0x2E2E3AFFU);
inline constexpr Color kPressed = Color::fromHex(0x3A3A48FFU);
inline constexpr Color kBorder = Color::fromHex(0x4A4A56FFU);
inline constexpr Color kText = Color::fromHex(0xE8E8ECFFU);
inline constexpr Color kTitle = Color::fromHex(0xF2F2F5FFU);
inline constexpr Color kLabel = Color::fromHex(0xB4B4C0FFU);
inline constexpr Color kDimText = Color::fromHex(0x9A9AA6FFU);
inline constexpr Color kAccent = Color::fromHex(0x4C9AFFFFU);
inline constexpr Color kMarquee = Color::fromHex(0x4C9AFF26U);
inline constexpr Color kPending = Color::fromHex(0xF2C230FFU); ///< A wire being dragged.
inline constexpr Color kTarget = Color::fromHex(0x66BB6AFFU);  ///< A port it may go to.
inline constexpr Color kColorPort = Color::fromHex(0x8AB4F8FFU);
inline constexpr Color kUvPort = Color::fromHex(0xC58AF9FFU);
inline constexpr Color kMinimap = Color::fromHex(0x1A1A20E6U);
} // namespace theme

/// Shaped and measured texts at one font and size, made on first use and kept (UI thread only).
class TextCache {
public:
    TextCache(const coil::render::TextShaper& shaper, coil::render::FontId font, float size)
        : m_shaper(&shaper)
        , m_font(font)
        , m_size(size) {}

    /// `text` measured, or nullptr if it cannot be shaped (it is then not drawn).
    [[nodiscard]] const coil::render::MeasuredText* text(std::string_view text) const {
        const auto found = m_texts.find(text);
        if (found != m_texts.end()) {
            return &found->second;
        }
        coil::foundation::Expected<coil::render::MeasuredText> measured =
            coil::render::measureText(*m_shaper, m_font, m_size, text);
        if (!measured) {
            return nullptr;
        }
        return &m_texts.emplace(std::string{text}, std::move(*measured)).first->second;
    }

private:
    const coil::render::TextShaper* m_shaper;
    coil::render::FontId m_font;
    float m_size;
    mutable std::map<std::string, coil::render::MeasuredText, std::less<>> m_texts;
};

} // namespace material_editor
