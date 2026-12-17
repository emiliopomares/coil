#pragma once

#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clock.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace frame_cost {

inline constexpr coil::foundation::Size kSize{.width = 1600.0F, .height = 1000.0F};

/// A large user interface.
struct Scene {
    std::string name;
    std::unique_ptr<coil::core::Widget> root;
};

/// A panel full of controls, a long scrolled column, a list of a million items, and a graph of
/// 2,000 nodes and 3,000 wires, near and from afar. Borrows `context` and `shaper`.
[[nodiscard]] coil::Expected<std::vector<Scene>> makeScenes(coil::core::UiContext& context,
                                                            const coil::render::TextShaper& shaper,
                                                            coil::render::FontId font);

/// What one frame takes: the medians of several, in milliseconds.
struct Cost {
    double layout = 0.0;
    double paint = 0.0; ///< Recording the draw commands.
    double draw = 0.0;  ///< Until the renderer has finished them.
    std::size_t commands = 0;
};

/// Lays out, paints and draws `root` in a target of kSize, again and again.
[[nodiscard]] coil::Expected<Cost> measure(coil::core::Widget& root,
                                           coil::render::RenderBackend& renderer,
                                           const coil::platform::Clock& clock);

/// Measures each scene with `renderer` and prints a table of the costs to `out`.
[[nodiscard]] coil::Expected<void> report(std::ostream& out, std::string_view title,
                                          const std::vector<Scene>& scenes,
                                          coil::render::RenderBackend& renderer,
                                          const coil::platform::Clock& clock);

} // namespace frame_cost
