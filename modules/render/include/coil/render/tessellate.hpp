#pragma once

#include <coil/render/mesh.hpp>
#include <coil/render/path.hpp>

namespace coil::render {

/// Default flattening tolerance, in DIPs: curves stay within it, which is under a fifth of a pixel
/// at a display scale of 3.
inline constexpr float kDefaultTolerance = 0.05F;

/// Triangles covering the inside of `path` under `rule`, every sub-path closed, plus a one-pixel
/// fringe outside its outline (SPEC-0054 rules 1, 2 and 6). Empty when nothing is inside. `path`
/// must be finite; `tolerance` below 0.001 is raised to it.
[[nodiscard]] Mesh tessellateFill(const Path& path, FillRule rule,
                                  float tolerance = kDefaultTolerance);

/// Triangles covering `path` stroked with `style`, with a one-pixel fringe on each side (rules 1,
/// 3 and 6). Empty when the width is not finite and positive. `path` must be finite.
[[nodiscard]] Mesh tessellateStroke(const Path& path, const StrokeStyle& style,
                                    float tolerance = kDefaultTolerance);

} // namespace coil::render
