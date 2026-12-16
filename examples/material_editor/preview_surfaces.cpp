#include "preview_surfaces.hpp"

#include "evaluator.hpp"
#include "image_resize.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

namespace material_editor {

using coil::foundation::Expected;
using coil::render::SurfaceSize;

PreviewSurfaces::PreviewSurfaces(coil::render::RenderBackend& renderer)
    : m_renderer(&renderer) {}

Expected<void> PreviewSurfaces::update(const Evaluator& evaluator, const std::vector<NodeId>& shown,
                                       std::uint32_t side) {
    for (auto entry = m_entries.begin(); entry != m_entries.end();) {
        if (evaluator.preview(entry->first) != nullptr) {
            ++entry;
            continue;
        }
        if (const Expected<void> gone = m_renderer->destroySurface(entry->second.surface); !gone) {
            return gone;
        }
        entry = m_entries.erase(entry);
    }
    const SurfaceSize size{.width = side, .height = side};
    for (const NodeId id : shown) {
        const coil::Image* const preview = evaluator.preview(id);
        if (preview == nullptr || side == 0) {
            continue;
        }
        auto found = m_entries.find(id);
        if (found == m_entries.end()) {
            Expected<coil::render::SurfaceId> made = m_renderer->createSurface(size);
            if (!made) {
                return std::unexpected{made.error()};
            }
            found = m_entries.emplace(id, Entry{.surface = *made, .side = side}).first;
        }
        Entry& entry = found->second;
        if (entry.side == side && entry.version == evaluator.version(id)) {
            continue;
        }
        if (entry.side != side) {
            if (Expected<void> sized = m_renderer->resizeSurface(entry.surface, size); !sized) {
                return sized;
            }
            entry.side = side;
        }
        if (Expected<void> written =
                m_renderer->writeSurface(entry.surface, resized(*preview, side, side));
            !written) {
            return written;
        }
        entry.version = evaluator.version(id);
    }
    return {};
}

std::optional<coil::render::SurfaceId> PreviewSurfaces::find(NodeId id) const {
    const auto found = m_entries.find(id);
    return found == m_entries.end() ? std::nullopt : std::optional{found->second.surface};
}

Expected<void> PreviewSurfaces::release() {
    Expected<void> outcome;
    for (const auto& [id, entry] : m_entries) {
        if (const Expected<void> gone = m_renderer->destroySurface(entry.surface);
            !gone && outcome) {
            outcome = gone;
        }
    }
    m_entries.clear();
    return outcome;
}

} // namespace material_editor
