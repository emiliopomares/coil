#include "image_library.hpp"

#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

ImageId ImageLibrary::add(std::string path, const coil::Image& image) {
    const auto id = static_cast<ImageId>(m_pictures.size() + 1);
    m_pictures.push_back(std::make_shared<const Picture>(
        Picture{.id = id, .path = std::move(path), .pyramid = Pyramid{image}}));
    return id;
}

const Picture* ImageLibrary::find(ImageId id) const noexcept {
    const auto found = std::ranges::find(m_pictures, id, [](const auto& held) { return held->id; });
    return found == m_pictures.end() ? nullptr : found->get();
}

std::string_view fileNameOf(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

coil::Image missingPicture() {
    constexpr coil::Pixel kMagenta{.r = 255, .g = 0, .b = 255, .a = 255};
    constexpr coil::Pixel kBlack{.r = 0, .g = 0, .b = 0, .a = 255};
    coil::Image image{2, 2};
    std::ranges::copy(std::array{kMagenta, kBlack, kBlack, kMagenta}, image.pixels().begin());
    return image;
}

} // namespace material_editor
