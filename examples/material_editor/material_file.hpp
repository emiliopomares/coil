#pragma once

#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>

#include <functional>
#include <string>
#include <string_view>

namespace material_editor {

/// What material files are named.
inline constexpr std::string_view kMaterialExtension = "coilmat";

/// `graph` as the text of a material file in `folder`: a line for the version, then one for each
/// node, in drawing order, and one for each wire. Pictures are named by their files, from `folder`
/// on if they are in it, so that a folder can be moved as a whole. Fails with InvalidArgument if a
/// picture's path has a line break.
[[nodiscard]] coil::foundation::Expected<std::string>
writeMaterial(const MaterialGraph& graph, const ImageLibrary& library, std::string_view folder);

/// The material that `text`, read from a file in `folder`, describes. `picture` gives the picture
/// in a file (an absolute path), or 0. Fails with InvalidArgument, naming the line, if the text is
/// not a material of a version this knows.
[[nodiscard]] coil::foundation::Expected<MaterialGraph>
readMaterial(std::string_view text, std::string_view folder,
             const std::function<ImageId(const std::string& path)>& picture);

/// `path` without its last part: "/a/b" for "/a/b/c", "" if it has only one.
[[nodiscard]] std::string_view folderOf(std::string_view path);

} // namespace material_editor
