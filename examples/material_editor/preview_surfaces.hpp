#pragma once

#include "evaluator.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace material_editor {

/// The renderer surfaces showing the nodes' previews, each kept at the exact pixel size it is
/// shown at (surfaces are drawn without smoothing). Nodes out of view keep what they had.
class PreviewSurfaces {
public:
    /// Borrows `renderer`, which must outlive the surfaces: call release() before it goes.
    explicit PreviewSurfaces(coil::render::RenderBackend& renderer);

    /// Brings the surfaces of the nodes `shown` up to date with `evaluator`, `side` pixels wide
    /// and high, and destroys those of nodes `evaluator` no longer knows.
    [[nodiscard]] coil::foundation::Expected<void>
    update(const Evaluator& evaluator, const std::vector<NodeId>& shown, std::uint32_t side);

    /// The surface showing node `id`, if it has been in view.
    [[nodiscard]] std::optional<coil::render::SurfaceId> find(NodeId id) const;

    /// Destroys every surface.
    [[nodiscard]] coil::foundation::Expected<void> release();

private:
    struct Entry {
        coil::render::SurfaceId surface;
        std::uint32_t side = 0;
        std::uint64_t version = 0; ///< Of the preview it shows; 0: nothing yet.
    };

    coil::render::RenderBackend* m_renderer;
    std::map<NodeId, Entry> m_entries;
};

} // namespace material_editor
