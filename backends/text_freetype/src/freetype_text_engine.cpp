#include "utf8.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/text.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <freetype/freetype.h>
#include <freetype/ftimage.h>
#include <freetype/fttypes.h>
#include <hb.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::text_freetype {

namespace {

struct FtLibraryDeleter {
    void operator()(FT_Library library) const noexcept { FT_Done_FreeType(library); }
};

struct FtFaceDeleter {
    void operator()(FT_Face face) const noexcept { FT_Done_Face(face); }
};

struct HbFaceDeleter {
    void operator()(hb_face_t* face) const noexcept { hb_face_destroy(face); }
};

struct HbFontDeleter {
    void operator()(hb_font_t* font) const noexcept { hb_font_destroy(font); }
};

struct HbBufferDeleter {
    void operator()(hb_buffer_t* buffer) const noexcept { hb_buffer_destroy(buffer); }
};

using FtLibraryPtr = std::unique_ptr<FT_LibraryRec_, FtLibraryDeleter>;
using FtFacePtr = std::unique_ptr<FT_FaceRec_, FtFaceDeleter>;
using HbFacePtr = std::unique_ptr<hb_face_t, HbFaceDeleter>;
using HbFontPtr = std::unique_ptr<hb_font_t, HbFontDeleter>;
using HbBufferPtr = std::unique_ptr<hb_buffer_t, HbBufferDeleter>;

/// One loaded font. Members are destroyed in reverse order, so both libraries release the face
/// before the bytes they read from. FreeType and HarfBuzz each get their own copy, in the
/// character type their API takes, so no pointer cast is needed (SPEC-0032 Change Log).
struct Font {
    std::vector<FT_Byte> ftBytes; // unsigned char, for FreeType
    std::vector<char> hbBytes;    // char, for HarfBuzz
    FtFacePtr ftFace;
    HbFacePtr hbFace;
    HbFontPtr hbFont;
    float unitsPerEm = 0.0F;
    std::uint32_t glyphCount = 0;
};

bool isValidSize(float size) {
    return std::isfinite(size) && size > 0.0F;
}

/// Copies `data` (rule 2) and opens it with FreeType and HarfBuzz; InvalidArgument if either
/// can't read it.
Expected<std::unique_ptr<Font>> openFont(FT_Library library, std::span<const std::byte> data) {
    if (data.empty() || data.size() > static_cast<std::size_t>(INT_MAX)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "font data is empty or too large");
    }
    auto font = std::make_unique<Font>();
    font->ftBytes.resize(data.size());
    std::ranges::transform(data, font->ftBytes.begin(),
                           [](std::byte byte) { return std::to_integer<FT_Byte>(byte); });
    font->hbBytes.resize(data.size());
    std::ranges::transform(data, font->hbBytes.begin(),
                           [](std::byte byte) { return std::to_integer<char>(byte); });

    const auto size = static_cast<FT_Long>(font->ftBytes.size());
    FT_Face face = nullptr;
    if (const FT_Error error = FT_New_Memory_Face(library, font->ftBytes.data(), size, 0, &face);
        error != 0) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("FreeType cannot open the font (error {})", error));
    }
    font->ftFace.reset(face);
    if (!FT_IS_SCALABLE(face) || face->num_glyphs <= 0) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the font has no scalable glyphs");
    }

    hb_blob_t* blob =
        hb_blob_create(font->hbBytes.data(), static_cast<unsigned int>(font->hbBytes.size()),
                       HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    font->hbFace.reset(hb_face_create(blob, 0));
    hb_blob_destroy(blob); // The face keeps its own reference.
    const unsigned int glyphs = hb_face_get_glyph_count(font->hbFace.get());
    const unsigned int upem = hb_face_get_upem(font->hbFace.get());
    if (glyphs == 0 || upem == 0) {
        return makeUnexpected(ErrorCode::InvalidArgument, "HarfBuzz cannot read the font");
    }
    font->hbFont.reset(hb_font_create(font->hbFace.get()));
    // Font units in, font units out: positions are scaled to DIPs in float (rule 4).
    hb_font_set_scale(font->hbFont.get(), static_cast<int>(upem), static_cast<int>(upem));
    font->unitsPerEm = static_cast<float>(upem);
    font->glyphCount = glyphs;
    return font;
}

/// Copies FreeType's rendered bitmap row by row, dropping the row padding (rule 6).
Expected<render::GlyphBitmap> copyBitmap(const FT_GlyphSlotRec_& slot) {
    const FT_Bitmap& source = slot.bitmap;
    render::GlyphBitmap bitmap{.width = source.width,
                               .height = source.rows,
                               .left = slot.bitmap_left,
                               .top = slot.bitmap_top,
                               .coverage = {}};
    if (source.width == 0 || source.rows == 0) {
        return render::GlyphBitmap{
            .width = 0, .height = 0, .left = bitmap.left, .top = bitmap.top, .coverage = {}};
    }
    if (source.pixel_mode != FT_PIXEL_MODE_GRAY || source.num_grays != 256) {
        return makeUnexpected(ErrorCode::Internal, "FreeType did not render 8-bit greyscale");
    }
    const auto stride = static_cast<std::size_t>(std::abs(source.pitch));
    const std::span<const unsigned char> rows{source.buffer, stride * source.rows};
    bitmap.coverage.reserve(static_cast<std::size_t>(source.width) * source.rows);
    for (std::size_t row = 0; row < source.rows; ++row) {
        // A negative pitch stores the rows bottom to top.
        const std::size_t stored = source.pitch >= 0 ? row : source.rows - 1 - row;
        const std::span<const unsigned char> line = rows.subspan(stored * stride, source.width);
        for (const unsigned char value : line) {
            bitmap.coverage.push_back(value);
        }
    }
    return bitmap;
}

} // namespace

struct FreeTypeTextEngine::Impl {
    FtLibraryPtr library;                     // Destroyed last: every face belongs to it.
    std::vector<std::unique_ptr<Font>> fonts; // FontId N is fonts[N - 1].

    /// The font, after checking that it exists (NotFound) and that `size` is valid
    /// (InvalidArgument), in that order (SPEC-0031 §4.3).
    [[nodiscard]] Expected<Font*> find(render::FontId id, float size) const {
        if (id.value == 0 || id.value > fonts.size()) {
            return makeUnexpected(ErrorCode::NotFound, "unknown font");
        }
        if (!isValidSize(size)) {
            return makeUnexpected(ErrorCode::InvalidArgument, "size must be finite and > 0");
        }
        return fonts.at(id.value - 1).get();
    }
};

FreeTypeTextEngine::FreeTypeTextEngine(Key /*key*/, std::unique_ptr<Impl> impl)
    : m_impl(std::move(impl)) {}

FreeTypeTextEngine::~FreeTypeTextEngine() = default;

Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine() {
    FT_Library library = nullptr;
    if (const FT_Error error = FT_Init_FreeType(&library); error != 0) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("FreeType cannot initialize (error {})", error));
    }
    auto impl = std::make_unique<FreeTypeTextEngine::Impl>();
    impl->library.reset(library);
    return std::make_unique<FreeTypeTextEngine>(FreeTypeTextEngine::Key{}, std::move(impl));
}

Expected<render::FontId> FreeTypeTextEngine::loadFont(std::span<const std::byte> data) {
    Expected<std::unique_ptr<Font>> font = openFont(m_impl->library.get(), data);
    if (!font) {
        return std::unexpected(std::move(font.error()));
    }
    m_impl->fonts.push_back(std::move(*font));
    return render::FontId{m_impl->fonts.size()};
}

Expected<render::FontMetrics> FreeTypeTextEngine::metrics(render::FontId font, float size) const {
    const Expected<Font*> found = m_impl->find(font, size);
    if (!found) {
        return std::unexpected(found.error());
    }
    hb_font_extents_t extents{};
    hb_font_get_h_extents((*found)->hbFont.get(), &extents);
    const float scale = size / (*found)->unitsPerEm;
    return render::FontMetrics{.ascent = static_cast<float>(extents.ascender) * scale,
                               .descent = -static_cast<float>(extents.descender) * scale,
                               .lineGap = static_cast<float>(extents.line_gap) * scale};
}

Expected<render::ShapedRun> FreeTypeTextEngine::shape(render::FontId font, float size,
                                                      std::string_view utf8) const {
    const Expected<Font*> found = m_impl->find(font, size);
    if (!found) {
        return std::unexpected(found.error());
    }
    if (!detail::isValidUtf8(utf8)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "text is not valid UTF-8");
    }
    if (utf8.size() > static_cast<std::size_t>(INT_MAX)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "text is too long");
    }
    const HbBufferPtr buffer{hb_buffer_create()};
    const std::span<const char> text{utf8};
    const auto length = static_cast<int>(text.size());
    hb_buffer_add_utf8(buffer.get(), text.data(), length, 0, length);
    hb_buffer_set_direction(buffer.get(), HB_DIRECTION_LTR);
    hb_buffer_guess_segment_properties(buffer.get()); // Script and language; direction is kept.
    hb_shape((*found)->hbFont.get(), buffer.get(), nullptr, 0);

    unsigned int count = 0;
    const hb_glyph_info_t* infoData = hb_buffer_get_glyph_infos(buffer.get(), &count);
    const hb_glyph_position_t* positionData = hb_buffer_get_glyph_positions(buffer.get(), &count);
    const std::span<const hb_glyph_info_t> infos{infoData, count};
    const std::span<const hb_glyph_position_t> positions{positionData, count};

    const float scale = size / (*found)->unitsPerEm;
    render::ShapedRun run{.font = font, .size = size, .glyphs = {}, .advance = 0.0F};
    run.glyphs.reserve(count);
    std::int64_t pen = 0; // Font units.
    for (const auto& [info, position] : std::views::zip(infos, positions)) {
        run.glyphs.push_back(render::ShapedGlyph{
            .glyph = render::GlyphId{info.codepoint}, // After shaping, a glyph index.
            .position = {.x = static_cast<float>(pen + position.x_offset) * scale,
                         .y = -static_cast<float>(position.y_offset) * scale}, // HarfBuzz y is up.
            .advance = static_cast<float>(position.x_advance) * scale,
            .cluster = info.cluster});
        pen += position.x_advance;
    }
    run.advance = static_cast<float>(pen) * scale;
    return run;
}

Expected<render::GlyphBitmap>
FreeTypeTextEngine::rasterize(render::FontId font, render::GlyphId glyph, float pixelSize) const {
    const Expected<Font*> found = m_impl->find(font, pixelSize);
    if (!found) {
        return std::unexpected(found.error());
    }
    if (glyph.value >= (*found)->glyphCount) {
        return makeUnexpected(ErrorCode::NotFound, "the font has no such glyph");
    }
    FT_Face face = (*found)->ftFace.get();
    // 26.6 fixed point at 72 dpi: one point is one pixel. At least 1/64 px, so tiny sizes stay
    // valid; sizes FreeType can't represent are reported as Internal (§4.3).
    const double fixed = std::max(1.0, std::round(static_cast<double>(pixelSize) * 64.0));
    if (fixed > static_cast<double>(INT_MAX)) {
        return makeUnexpected(ErrorCode::Internal, "pixel size too large for FreeType");
    }
    if (const FT_Error error = FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(fixed), 72, 72);
        error != 0) {
        return makeUnexpected(ErrorCode::Internal,
                              std::format("FreeType cannot set the size (error {})", error));
    }
    constexpr auto kFlags =
        static_cast<std::int32_t>(FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_RENDER);
    if (const FT_Error error = FT_Load_Glyph(face, glyph.value, kFlags); error != 0) {
        return makeUnexpected(ErrorCode::Internal,
                              std::format("FreeType cannot render the glyph (error {})", error));
    }
    return copyBitmap(*face->glyph);
}

} // namespace coil::text_freetype
