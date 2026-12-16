#pragma once

#include "editor.hpp"

#include <string_view>

namespace material_editor {

/// Fills `editor`'s `document` with a mossy brick wall, showing most node kinds at work: bricks.png
/// and bricks_normal.png from `folder`, tiled, with moss where a noise says. A picture that cannot
/// be read is reported by the editor and its node left empty.
void loadSample(Document& document, Editor& editor, std::string_view folder);

} // namespace material_editor
