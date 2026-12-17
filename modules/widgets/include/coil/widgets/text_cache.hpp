#pragma once

#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace coil::widgets {

/// Shaped and measured texts in one font and size, made on first use and kept: for widgets that
/// draw many short texts which seldom change. Borrows the shaper, which must outlive it. UI thread
/// only.
class TextCache {
public:
    TextCache(const render::TextShaper& shaper, render::FontId font, float size)
        : m_shaper(&shaper)
        , m_font(font)
        , m_size(size) {}

    /// `text` measured, valid as long as the cache; nullptr if it cannot be shaped.
    [[nodiscard]] const render::MeasuredText* text(std::string_view text) const;

    /// As text(), but with the end replaced by an ellipsis if it is wider than `width`. A text of
    /// which not even the first character fits comes back as it is.
    [[nodiscard]] const render::MeasuredText* fitted(std::string_view text, float width) const;

private:
    const render::TextShaper* m_shaper;
    render::FontId m_font;
    float m_size;
    mutable std::map<std::string, render::MeasuredText, std::less<>> m_texts;
};

} // namespace coil::widgets
