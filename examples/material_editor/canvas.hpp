#pragma once

#include "document.hpp"
#include "material_graph.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// One end of a wire: a node's outlet, or one of its inlets.
struct Port {
    NodeId node = 0;
    std::optional<std::size_t> inlet; ///< None: the outlet.

    friend constexpr bool operator==(Port, Port) = default;
};

/// What the canvas asks its editor to do. Called inside its event handling: they must not destroy
/// the canvas (defer that). Any may be empty.
struct CanvasRequests {
    /// A menu of nodes to add at `at` (window DIPs). `wire`: a wire was dropped there, and the new
    /// node is to be connected to this port.
    std::function<void(coil::platform::WindowId, coil::foundation::Point at,
                       std::optional<Port> wire)>
        addNodeMenu;
    /// A menu about the selected nodes, at `at` (window DIPs).
    std::function<void(coil::platform::WindowId, coil::foundation::Point at)> nodeMenu;
    /// Choose a picture for Image node `id`.
    std::function<void(NodeId id)> chooseImage;
    /// Files were dropped at canvas point `at`, onto Image node `onto` if there is one there.
    std::function<void(const std::vector<std::string>& paths, coil::foundation::Point at,
                       std::optional<NodeId> onto)>
        dropFiles;
    /// The selection, zoom or anything else a status line shows changed.
    std::function<void()> viewChanged;
    /// One line about what the user did, e.g. "linked: Image #1 -> Multiply #2.A".
    std::function<void(std::string)> report;
};

/// The material's nodes and wires, on a coil::widgets::GraphCanvas. Each node is a coloured header
/// over its ports, its settings as sliders, and a preview of its result. Only ports of one type
/// connect, and a wire dropped on empty canvas asks for a node to add there. Every edit is a step
/// of the document.
class MaterialCanvas final : public coil::widgets::GraphCanvas {
public:
    static constexpr float kFontSize = 12.0F;

    /// Borrows `document` and `shaper`, which must outlive the canvas.
    MaterialCanvas(coil::core::UiContext& context, Document& document,
                   const coil::render::TextShaper& shaper, coil::render::FontId font);

    void setRequests(CanvasRequests requests);

    /// Where to find each node's preview: the surface showing it, if there is one.
    void setPreviews(std::function<std::optional<coil::render::SurfaceId>(NodeId)> previews);

    /// The document changed: shows it as it is now.
    void documentChanged();

    /// Adds a node of `kind` centred on canvas point `at` and selects it, connected to `wire` if
    /// given and possible. One undo step.
    NodeId addNode(NodeKind kind, coil::foundation::Point at, std::optional<Port> wire = {});
    /// Removes the selected nodes and their wires.
    void deleteSelection();
    /// Copies the selected nodes, with the wires between them, next to the originals, and selects
    /// the copies.
    void duplicateSelection();

    [[nodiscard]] bool showsPreviews() const noexcept { return m_showPreviews; }

    void setShowsPreviews(bool shown);

protected:
    void editBegins() override;
    void editEnds(coil::widgets::GraphEdit edit) override;
    void moveNodes(std::span<const coil::widgets::GraphMove> moves) override;
    [[nodiscard]] bool canConnect(coil::widgets::GraphPort outlet,
                                  coil::widgets::GraphPort inlet) const override;
    void connect(coil::widgets::GraphPort outlet, coil::widgets::GraphPort inlet) override;
    void disconnect(coil::widgets::GraphPort inlet) override;
    void viewChanged() override;
    [[nodiscard]] bool openMenu(coil::platform::WindowId window, coil::foundation::Point at,
                                std::optional<NodeId> node) override;
    void wireDropped(coil::platform::WindowId window, coil::foundation::Point at,
                     coil::widgets::GraphPort port) override;
    [[nodiscard]] bool filesDropped(const std::vector<std::string>& paths,
                                    coil::foundation::Point at,
                                    std::optional<NodeId> node) override;
    void paintBody(coil::render::Painter& painter, NodeId id,
                   coil::foundation::Rect body) const override;
    [[nodiscard]] BodyPress bodyPressed(NodeId id, coil::foundation::Point at) override;
    void bodyDragged(NodeId id, coil::foundation::Point at) override;
    void bodyReleased(NodeId id) override;
    [[nodiscard]] std::optional<coil::platform::CursorShape>
    bodyCursor(NodeId id, coil::foundation::Point at) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    [[nodiscard]] const MaterialGraph& material() const noexcept { return m_document->graph(); }

    /// The setting of node `id` (for an Image node, its file button) at `window`, if any.
    [[nodiscard]] std::optional<std::size_t> fieldAt(NodeId id,
                                                     coil::foundation::Point window) const;
    [[nodiscard]] std::optional<ValueType> typeOf(Port port) const;
    void report(std::string line) const;
    /// Sets the setting being dragged from where the pointer is along its slider.
    void slide(NodeId id, coil::foundation::Point window);
    void paintFields(coil::render::Painter& painter, const Node& node) const;

    Document* m_document;
    CanvasRequests m_requests;
    std::function<std::optional<coil::render::SurfaceId>(NodeId)> m_previews;
    std::size_t m_sliding = 0; ///< The setting being dragged, during a drag in a body.
    bool m_showPreviews = true;
};

/// The colour of a node's header, by family.
[[nodiscard]] coil::render::Color headerColor(NodeKind kind) noexcept;

/// A setting as its slider shows it: "0.50", or "8" if whole.
[[nodiscard]] std::string valueText(const ParamSpec& spec, float value);

} // namespace material_editor
