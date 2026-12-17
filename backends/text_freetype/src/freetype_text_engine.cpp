#include "utf8.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/text.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <freetype/freetype.h>
#include <freetype/ftimage.h>
#include <freetype/fttypes.h>
#include <hb-ot.h>
#include <hb.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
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

struct HbBlobDeleter {
    void operator()(hb_blob_t* blob) const noexcept { hb_blob_destroy(blob); }
};

using HbBlobPtr = std::unique_ptr<hb_blob_t, HbBlobDeleter>;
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
    bool hasPictures = false; ///< Some glyphs are PNG pictures.
    bool hasColors = false;   ///< Some glyphs have their own colours.
};

bool isValidSize(float size) {
    return std::isfinite(size) && size > 0.0F;
}

/// Completes `font`, whose FreeType face is `face`, with HarfBuzz's view of the same face, number
/// `index` in `blob`.
Expected<std::unique_ptr<Font>> finishFont(std::unique_ptr<Font> font, FT_Face face,
                                           const HbBlobPtr& blob, unsigned int index) {
    font->ftFace.reset(face);
    font->hbFace.reset(hb_face_create(blob.get(), index)); // It keeps its own reference.
    const unsigned int glyphs = hb_face_get_glyph_count(font->hbFace.get());
    const unsigned int upem = hb_face_get_upem(font->hbFace.get());
    if (glyphs == 0 || upem == 0) {
        return makeUnexpected(ErrorCode::InvalidArgument, "HarfBuzz cannot read the font");
    }
    font->hasPictures = hb_ot_color_has_png(font->hbFace.get()) != 0;
    font->hasColors = font->hasPictures || hb_ot_color_has_layers(font->hbFace.get()) != 0;
    if ((!FT_IS_SCALABLE(face) && !font->hasPictures) || face->num_glyphs <= 0) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the font has no scalable glyphs");
    }
    font->hbFont.reset(hb_font_create(font->hbFace.get()));
    // Font units in, font units out: positions are scaled to DIPs in float (rule 4).
    hb_font_set_scale(font->hbFont.get(), static_cast<int>(upem), static_cast<int>(upem));
    font->unitsPerEm = static_cast<float>(upem);
    font->glyphCount = glyphs;
    return font;
}

std::unexpected<Error> cannotOpen(FT_Error error) {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          std::format("FreeType cannot open the font (error {})", error));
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
        return cannotOpen(error);
    }
    const HbBlobPtr blob{hb_blob_create(font->hbBytes.data(),
                                        static_cast<unsigned int>(font->hbBytes.size()),
                                        HB_MEMORY_MODE_READONLY, nullptr, nullptr)};
    return finishFont(std::move(font), face, blob, 0);
}

/// Opens face `index` of the file at `path`: FreeType reads what it needs of it, and HarfBuzz maps
/// it into memory.
Expected<std::unique_ptr<Font>> openFontFile(FT_Library library, const std::filesystem::path& path,
                                             unsigned int index) {
    const std::string name = path.string();
    const HbBlobPtr blob{hb_blob_create_from_file_or_fail(name.c_str())};
    if (blob == nullptr) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no font file at {}", name));
    }
    FT_Face face = nullptr;
    if (const FT_Error error =
            FT_New_Face(library, name.c_str(), static_cast<FT_Long>(index), &face);
        error != 0) {
        return cannotOpen(error);
    }
    return finishFont(std::make_unique<Font>(), face, blob, index);
}

/// A part of a picture, in its pixels.
struct Part {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
};

/// How much of pixel `index` is between `from` and `to`.
double shareOf(std::uint32_t index, double from, double to) {
    return std::max(0.0, std::min(to, index + 1.0) - std::max(from, static_cast<double>(index)));
}

/// The mean of the pixels in `part` of `picture`, weighted by their alpha.
Pixel meanOf(const Image& picture, Part part) {
    const auto endOf = [](double to, std::uint32_t most) {
        return std::min(most, static_cast<std::uint32_t>(std::ceil(to)));
    };
    const std::uint32_t right = endOf(part.x1, picture.width());
    const std::uint32_t bottom = endOf(part.y1, picture.height());
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    double alpha = 0.0;
    double area = 0.0;
    for (auto y = static_cast<std::uint32_t>(part.y0); y < bottom; ++y) {
        for (auto x = static_cast<std::uint32_t>(part.x0); x < right; ++x) {
            const double share = shareOf(x, part.x0, part.x1) * shareOf(y, part.y0, part.y1);
            const Pixel pixel = picture.pixel(x, y).value_or(Pixel{});
            red += share * pixel.a * pixel.r;
            green += share * pixel.a * pixel.g;
            blue += share * pixel.a * pixel.b;
            alpha += share * pixel.a;
            area += share;
        }
    }
    if (alpha <= 0.0 || area <= 0.0) {
        return {};
    }
    const auto component = [](double value) {
        return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
    };
    return {.r = component(red / alpha),
            .g = component(green / alpha),
            .b = component(blue / alpha),
            .a = component(alpha / area)};
}

/// FreeType's premultiplied blue, green, red and alpha as a pixel.
Pixel straight(std::span<const unsigned char> bgra) {
    const unsigned int alpha = bgra.back();
    const auto component = [alpha](unsigned char value) {
        return static_cast<std::uint8_t>(
            alpha == 0 ? 0U : std::min(255U, ((value * 255U) + (alpha / 2U)) / alpha));
    };
    return {.r = component(bgra.subspan(2).front()),
            .g = component(bgra.subspan(1).front()),
            .b = component(bgra.front()),
            .a = static_cast<std::uint8_t>(alpha)};
}

/// `picture` resized to `width` x `height` pixels, each the mean of those it covers, weighted by
/// their alpha.
std::vector<Pixel> resized(const Image& picture, std::uint32_t width, std::uint32_t height) {
    std::vector<Pixel> pixels;
    pixels.reserve(static_cast<std::size_t>(width) * height);
    const double stepX = static_cast<double>(picture.width()) / width;
    const double stepY = static_cast<double>(picture.height()) / height;
    for (std::uint32_t row = 0; row < height; ++row) {
        for (std::uint32_t column = 0; column < width; ++column) {
            pixels.push_back(meanOf(picture, {.x0 = column * stepX,
                                              .y0 = row * stepY,
                                              .x1 = (column + 1) * stepX,
                                              .y1 = (row + 1) * stepY}));
        }
    }
    return pixels;
}

/// Copies FreeType's rendered bitmap row by row, dropping the row padding (rule 6).
Expected<render::GlyphBitmap> copyBitmap(const FT_GlyphSlotRec_& slot) {
    const FT_Bitmap& source = slot.bitmap;
    render::GlyphBitmap bitmap{.width = source.width,
                               .height = source.rows,
                               .left = slot.bitmap_left,
                               .top = slot.bitmap_top,
                               .coverage = {},
                               .colors = {}};
    if (source.width == 0 || source.rows == 0) {
        bitmap.width = 0;
        bitmap.height = 0;
        return bitmap;
    }
    const bool colored = source.pixel_mode == FT_PIXEL_MODE_BGRA;
    if (!colored && (source.pixel_mode != FT_PIXEL_MODE_GRAY || source.num_grays != 256)) {
        return makeUnexpected(ErrorCode::Internal, "FreeType did not render 8-bit greyscale");
    }
    const auto stride = static_cast<std::size_t>(std::abs(source.pitch));
    const std::span<const unsigned char> rows{source.buffer, stride * source.rows};
    const std::size_t bytes = std::size_t{source.width} * (colored ? 4 : 1);
    for (std::size_t row = 0; row < source.rows; ++row) {
        // A negative pitch stores the rows bottom to top.
        const std::size_t stored = source.pitch >= 0 ? row : source.rows - 1 - row;
        const std::span<const unsigned char> line = rows.subspan(stored * stride, bytes);
        if (colored) {
            for (std::size_t at = 0; at < bytes; at += 4) {
                bitmap.colors.push_back(straight(line.subspan(at, 4)));
            }
        } else {
            bitmap.coverage.append_range(line);
        }
    }
    return bitmap;
}

} // namespace

struct FreeTypeTextEngine::Impl {
    FtLibraryPtr library;                     // Destroyed last: every face belongs to it.
    std::vector<std::unique_ptr<Font>> fonts; // FontId N is fonts[N - 1].

    std::vector<render::FontId> fallbacks;
    PngDecoder decodePng;

    /// What shape() is making.
    struct Shaping {
        render::ShapedRun run;
        std::string_view text;
        double pen = 0.0; ///< In ems.
    };

    /// The glyphs of bytes `from` to `to` of `shaping`'s text with one font.
    struct Piece {
        HbBufferPtr buffer;
        std::span<const hb_glyph_info_t> infos;
        std::span<const hb_glyph_position_t> positions;
    };

    [[nodiscard]] Font* fontOf(render::FontId id) const { return fonts.at(id.value - 1).get(); }

    [[nodiscard]] Piece shapePiece(render::FontId id, std::string_view text, std::size_t from,
                                   std::size_t to) const {
        Piece piece{.buffer = HbBufferPtr{hb_buffer_create()}, .infos = {}, .positions = {}};
        hb_buffer_t* const buffer = piece.buffer.get();
        const std::span<const char> bytes{text};
        hb_buffer_add_utf8(buffer, bytes.data(), static_cast<int>(bytes.size()),
                           static_cast<unsigned int>(from), static_cast<int>(to - from));
        hb_buffer_set_direction(buffer, HB_DIRECTION_LTR);
        hb_buffer_guess_segment_properties(buffer); // Script and language; direction is kept.
        hb_shape(fontOf(id)->hbFont.get(), buffer, nullptr, 0);
        unsigned int count = 0;
        const hb_glyph_info_t* const infos = hb_buffer_get_glyph_infos(buffer, &count);
        piece.infos = {infos, count};
        piece.positions = {hb_buffer_get_glyph_positions(buffer, &count), count};
        return piece;
    }

    /// Adds glyphs `first` to `last` of `piece`, which are from font `id`.
    void append(Shaping& shaping, render::FontId id, const Piece& piece, std::size_t first,
                std::size_t last) const {
        const double em = fontOf(id)->unitsPerEm;
        render::ShapedRun& run = shaping.run;
        for (std::size_t i = first; i < last; ++i) {
            const hb_glyph_info_t& info = piece.infos.subspan(i).front();
            const hb_glyph_position_t& position = piece.positions.subspan(i).front();
            run.glyphs.push_back(render::ShapedGlyph{
                .glyph = render::GlyphId{info.codepoint}, // After shaping, a glyph index.
                .position = {.x = static_cast<float>((shaping.pen + (position.x_offset / em)) *
                                                     run.size),
                             // HarfBuzz y is up.
                             .y = static_cast<float>(-position.y_offset / em * run.size)},
                .advance = static_cast<float>(position.x_advance / em * run.size),
                .cluster = info.cluster,
                .font = id == run.font ? render::FontId{} : id});
            shaping.pen += position.x_advance / em;
        }
    }

    /// Adds bytes `from` to `to` of the text, with the first of `chain` that has them.
    void shapeWith(std::span<const render::FontId> chain, Shaping& shaping, std::size_t from,
                   std::size_t to) const {
        const render::FontId id = chain.front();
        const std::span<const render::FontId> rest = chain.subspan(1);
        const Piece piece = shapePiece(id, shaping.text, from, to);
        // Runs of clusters that this font has, or lacks.
        std::size_t first = 0;
        while (first < piece.infos.size()) {
            const bool lacks = lacksCluster(id, piece, shaping.text, first, to);
            std::size_t last = endOfCluster(piece, first);
            while (last < piece.infos.size() &&
                   lacksCluster(id, piece, shaping.text, last, to) == lacks) {
                last = endOfCluster(piece, last);
            }
            if (!lacks) {
                append(shaping, id, piece, first, last);
            } else if (!rest.empty()) {
                shapeWith(rest, shaping, piece.infos.subspan(first).front().cluster,
                          startOf(piece, last, to));
            } else {
                // Nobody has it: the text's own font shows that.
                const Piece missing = shapePiece(shaping.run.font, shaping.text,
                                                 piece.infos.subspan(first).front().cluster,
                                                 startOf(piece, last, to));
                append(shaping, shaping.run.font, missing, 0, missing.infos.size());
            }
            first = last;
        }
    }

    /// The first byte of glyph `index`'s cluster; `end` after the last glyph.
    static std::size_t startOf(const Piece& piece, std::size_t index, std::size_t end) {
        return index < piece.infos.size() ? piece.infos.subspan(index).front().cluster : end;
    }

    /// The first glyph after the cluster that starts at glyph `first`.
    static std::size_t endOfCluster(const Piece& piece, std::size_t first) {
        std::size_t last = first + 1;
        while (last < piece.infos.size() && startOf(piece, last, 0) == startOf(piece, first, 0)) {
            ++last;
        }
        return last;
    }

    /// Whether another font should show the cluster that starts at glyph `first`.
    [[nodiscard]] bool lacksCluster(render::FontId id, const Piece& piece, std::string_view text,
                                    std::size_t first, std::size_t end) const {
        constexpr std::string_view kEmojiForm = "\xEF\xB8\x8F"; // U+FE0F
        const std::size_t last = endOfCluster(piece, first);
        const std::size_t from = startOf(piece, first, end);
        return std::ranges::contains(piece.infos.subspan(first, last - first), 0U,
                                     &hb_glyph_info_t::codepoint) ||
               (!fontOf(id)->hasColors &&
                text.substr(from, startOf(piece, last, end) - from).contains(kEmojiForm));
    }

    /// `glyph` of `font` as the PNG picture that the font has of it; nullopt if it has none.
    [[nodiscard]] Expected<std::optional<render::GlyphBitmap>>
    picture(const Font& font, render::GlyphId glyph, float pixelSize) const {
        if (!font.hasPictures || !decodePng) {
            return std::nullopt;
        }
        const HbBlobPtr blob{hb_ot_color_glyph_reference_png(font.hbFont.get(), glyph.value)};
        unsigned int size = 0;
        const char* const data = hb_blob_get_data(blob.get(), &size);
        hb_glyph_extents_t extents{};
        if (size == 0 || hb_font_get_glyph_extents(font.hbFont.get(), glyph.value, &extents) == 0) {
            return std::nullopt;
        }
        const Expected<Image> image = decodePng(std::as_bytes(std::span{data, size}));
        if (!image) {
            return std::unexpected{image.error()};
        }
        const float scale = pixelSize / font.unitsPerEm;
        const auto pixels = [scale](int units) {
            return static_cast<std::int32_t>(std::lround(static_cast<float>(units) * scale));
        };
        render::GlyphBitmap bitmap{
            .width = static_cast<std::uint32_t>(std::max(pixels(extents.width), 1)),
            .height = static_cast<std::uint32_t>(std::max(pixels(-extents.height), 1)),
            .left = pixels(extents.x_bearing),
            .top = pixels(extents.y_bearing),
            .coverage = {},
            .colors = {}};
        bitmap.colors = resized(*image, bitmap.width, bitmap.height);
        return bitmap;
    }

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

Expected<render::FontId> FreeTypeTextEngine::loadFontFile(const std::filesystem::path& path,
                                                          unsigned int face) {
    Expected<std::unique_ptr<Font>> font = openFontFile(m_impl->library.get(), path, face);
    if (!font) {
        return std::unexpected(std::move(font.error()));
    }
    m_impl->fonts.push_back(std::move(*font));
    return render::FontId{m_impl->fonts.size()};
}

void FreeTypeTextEngine::setFallbacks(std::vector<render::FontId> fonts) {
    COIL_EXPECTS(std::ranges::all_of(fonts, [this](render::FontId font) {
        return font.value > 0 && font.value <= m_impl->fonts.size();
    }));
    m_impl->fallbacks = std::move(fonts);
}

void FreeTypeTextEngine::setPngDecoder(PngDecoder decoder) {
    m_impl->decodePng = std::move(decoder);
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
    std::vector<render::FontId> chain{font};
    std::ranges::copy_if(m_impl->fallbacks, std::back_inserter(chain),
                         [font](render::FontId fallback) { return fallback != font; });
    Impl::Shaping shaping{.run = {.font = font, .size = size, .glyphs = {}, .advance = 0.0F},
                          .text = utf8};
    shaping.run.glyphs.reserve(utf8.size());
    m_impl->shapeWith(chain, shaping, 0, utf8.size());
    shaping.run.advance = static_cast<float>(shaping.pen * size);
    return std::move(shaping.run);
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
    Expected<std::optional<render::GlyphBitmap>> picture =
        m_impl->picture(**found, glyph, pixelSize);
    if (!picture) {
        return std::unexpected{picture.error()};
    }
    if (*picture) {
        return **std::move(picture);
    }
    FT_Face face = (*found)->ftFace.get();
    if (!FT_IS_SCALABLE(face)) {
        return render::GlyphBitmap{}; // Pictures that cannot be read.
    }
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
    constexpr auto kFlags = static_cast<std::int32_t>(FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP |
                                                      FT_LOAD_RENDER | FT_LOAD_COLOR);
    if (const FT_Error error = FT_Load_Glyph(face, glyph.value, kFlags); error != 0) {
        return makeUnexpected(ErrorCode::Internal,
                              std::format("FreeType cannot render the glyph (error {})", error));
    }
    return copyBitmap(*face->glyph);
}

} // namespace coil::text_freetype
