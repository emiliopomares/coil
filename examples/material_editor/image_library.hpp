#pragma once

#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// A picture read from a file.
struct Picture {
    ImageId id = 0;
    std::string path;
    Pyramid pyramid;
};

/// The pictures the material's Image nodes show, by id. Pictures are never changed or removed, so
/// an id always means the same pixels (undo and the evaluator's cache rely on it). Copies share the
/// pictures, so they are cheap, and may be read on other threads.
class ImageLibrary {
public:
    /// Keeps `image`, read from `path`; returns its id (never 0).
    ImageId add(std::string path, const coil::Image& image);

    /// The picture with `id`, or nullptr.
    [[nodiscard]] const Picture* find(ImageId id) const noexcept;

private:
    std::vector<std::shared_ptr<const Picture>> m_pictures;
};

/// What an Image node shows for a picture that cannot be read: magenta and black squares.
[[nodiscard]] coil::Image missingPicture();

/// The last part of `path`, after its final '/' or '\\'.
[[nodiscard]] std::string_view fileNameOf(std::string_view path);

} // namespace material_editor
