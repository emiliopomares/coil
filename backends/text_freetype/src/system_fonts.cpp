#include <coil/render/text.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace coil::text_freetype {

namespace {

/// Where the systems keep fonts with what most fonts lack: scripts first, then symbols, then emoji,
/// so that a symbol that can be both is text unless it asks to be an emoji.
#ifdef _WIN32
constexpr std::array<std::string_view, 5> kFonts{
    "C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/malgun.ttf",
    "C:/Windows/Fonts/seguisym.ttf", "C:/Windows/Fonts/seguiemj.ttf"};
#elifdef __APPLE__
constexpr std::array<std::string_view, 5> kFonts{
    "/System/Library/Fonts/Hiragino Sans GB.ttc", "/System/Library/Fonts/AppleSDGothicNeo.ttc",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "/System/Library/Fonts/Apple Symbols.ttf", "/System/Library/Fonts/Apple Color Emoji.ttc"};
#else
constexpr std::array<std::string_view, 7> kFonts{
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
    "/usr/share/fonts/noto/NotoColorEmoji.ttf"};
#endif

} // namespace

std::size_t useSystemFallbacks(FreeTypeTextEngine& engine) {
    std::vector<render::FontId> found;
    for (const std::string_view name : kFonts) {
        const std::filesystem::path path{name};
        std::error_code failure;
        if (!std::filesystem::is_regular_file(path, failure)) {
            continue;
        }
        if (const auto font = engine.loadFontFile(path)) {
            found.push_back(*font);
        }
    }
    const std::size_t count = found.size();
    engine.setFallbacks(std::move(found));
    return count;
}

} // namespace coil::text_freetype
