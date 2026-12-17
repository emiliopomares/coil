#include <coil/foundation/error.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/widgets/text_cache.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace coil::widgets {

const render::MeasuredText* TextCache::text(std::string_view text) const {
    const auto found = m_texts.find(text);
    if (found != m_texts.end()) {
        return &found->second;
    }
    foundation::Expected<render::MeasuredText> measured =
        render::measureText(*m_shaper, m_font, m_size, text);
    if (!measured) {
        return nullptr;
    }
    return &m_texts.emplace(std::string{text}, std::move(*measured)).first->second;
}

const render::MeasuredText* TextCache::fitted(std::string_view text, float width) const {
    const render::MeasuredText* line = this->text(text);
    std::string kept{text};
    while (line != nullptr && line->size.width > width) {
        // The end gives way, whole UTF-8 characters at a time.
        while (!kept.empty() && (static_cast<unsigned char>(kept.back()) & 0xC0U) == 0x80U) {
            kept.pop_back();
        }
        if (kept.size() <= 1) {
            return line;
        }
        kept.pop_back();
        line = this->text(kept + "…");
    }
    return line;
}

} // namespace coil::widgets
