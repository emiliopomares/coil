#include "image_library.hpp"

#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

ImageId ImageLibrary::add(std::string path, const coil::Image& image) {
    const auto id = static_cast<ImageId>(m_pictures.size() + 1);
    m_pictures.push_back(Picture{.id = id, .path = std::move(path), .pyramid = Pyramid{image}});
    return id;
}

const Picture* ImageLibrary::find(ImageId id) const noexcept {
    const auto found = std::ranges::find(m_pictures, id, &Picture::id);
    return found == m_pictures.end() ? nullptr : &*found;
}

std::string_view fileNameOf(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

} // namespace material_editor
