#pragma once

#include "document.hpp"
#include "material_graph.hpp"
#include "node_layout.hpp"
#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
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

/// The material's nodes and wires. Each node is a coloured header over its ports, its settings as
/// sliders, and a preview of its result.
///
/// Editing: drag a port to a port of the other side and the same type to connect them (a drag from
/// a connected inlet picks its wire up; one dropped on empty canvas asks for a node to add there).
/// Drag a slider to set it. Click selects a node, Shift adds or removes one, a drag on the empty
/// canvas selects what it touches; a drag on a selected node moves the selection.
///
/// View: the wheel zooms around the pointer; a middle or secondary drag pans. While a node is out
/// of view a minimap shows them all; drag in it to move the view.
class MaterialCanvas final : public coil::core::Widget {
public:
    static constexpr float kMinZoom = 0.25F;
    static constexpr float kMaxZoom = 2.0F;
    static constexpr float kFontSize = 12.0F;

    /// Borrows `document` and `shaper`, which must outlive the canvas.
    MaterialCanvas(coil::core::UiContext& context, Document& document,
                   const coil::render::TextShaper& shaper, coil::render::FontId font);

    void setRequests(CanvasRequests requests);

    /// Where to find each node's preview: the surface showing it, if there is one.
    void setPreviews(std::function<std::optional<coil::render::SurfaceId>(NodeId)> previews);

    /// The document changed: drops nodes that are gone from the selection, and repaints.
    void documentChanged();

    [[nodiscard]] const std::vector<NodeId>& selection() const noexcept { return m_selection; }

    void select(std::vector<NodeId> nodes);
    void selectAll();

    /// Adds a node of `kind` centred on canvas point `at` and selects it, connected to `wire` if
    /// given and possible. One undo step.
    NodeId addNode(NodeKind kind, coil::foundation::Point at, std::optional<Port> wire = {});
    /// Removes the selected nodes and their wires.
    void deleteSelection();
    /// Copies the selected nodes, with the wires between them, next to the originals, and selects
    /// the copies.
    void duplicateSelection();

    [[nodiscard]] float zoom() const noexcept { return m_zoom; }

    /// Zooms to `zoom` (limited), keeping the canvas point in the middle of the view.
    void setZoom(float zoom);
    /// Centres every node in the view, zoomed out if needed to fit.
    void frameAll();

    [[nodiscard]] bool showsPreviews() const noexcept { return m_showPreviews; }

    void setShowsPreviews(bool shown);

    [[nodiscard]] bool showsMinimap() const noexcept { return m_showMinimap; }

    void setShowsMinimap(bool shown);

    /// The mapping from canvas units to the window, from the last layout.
    [[nodiscard]] CanvasView view() const noexcept;

    /// The canvas point in the middle of the view.
    [[nodiscard]] coil::foundation::Point middle() const noexcept;

    /// The nodes at least partly in view.
    [[nodiscard]] std::vector<NodeId> visibleNodes() const;

    /// The minimap (window DIPs), while shown.
    [[nodiscard]] std::optional<coil::foundation::Rect> minimapBounds() const;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<coil::platform::CursorShape>
    cursor(coil::foundation::Point position) const override;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    struct Moving {
        coil::foundation::Point grab; ///< Canvas units.
        std::vector<Node> start;
    };

    struct Wiring {
        Port anchor;
        coil::foundation::Point pointer; ///< Window DIPs.
        std::optional<Port> target;
        bool pickedUp = false; ///< It was connected: dropped on nothing, it just goes.
    };

    struct Marquee {
        coil::foundation::Point anchor; ///< Canvas units.
        coil::foundation::Point pointer;
        std::vector<NodeId> before;
    };

    struct Panning {
        coil::foundation::Point last; ///< Window DIPs.
        float travelled = 0.0F;
    };

    struct Sliding {
        NodeId node = 0;
        std::size_t param = 0;
    };

    /// How the minimap maps canvas units to the window, fixed while it is dragged.
    struct MinimapDrag {
        CanvasView map;
    };

    struct Field {
        NodeId node = 0;
        std::size_t index = 0;
    };

    [[nodiscard]] const MaterialGraph& graph() const noexcept { return m_document->graph(); }

    [[nodiscard]] bool isSelected(NodeId id) const;
    [[nodiscard]] const Node* nodeAt(coil::foundation::Point window) const;
    [[nodiscard]] std::optional<Port> portAt(coil::foundation::Point window) const;
    [[nodiscard]] std::optional<Field> fieldAt(coil::foundation::Point window) const;
    [[nodiscard]] coil::foundation::Point portPoint(Port port) const;
    [[nodiscard]] std::optional<ValueType> typeOf(Port port) const;
    /// Whether a wire may run between the two ports.
    [[nodiscard]] bool fit(Port a, Port b) const;
    [[nodiscard]] CanvasView minimapMap() const;
    void centreOn(coil::foundation::Point canvas);
    void viewMoved();
    void report(std::string line) const;
    void link(Port a, Port b);
    void slide(const Sliding& sliding, coil::foundation::Point window);

    [[nodiscard]] coil::core::Reply onDown(const coil::core::PointerDown& down);
    [[nodiscard]] coil::core::Reply onPress(coil::foundation::Point window, bool shift);
    [[nodiscard]] coil::core::Reply pressPort(Port port, coil::foundation::Point window);
    [[nodiscard]] coil::core::Reply pressField(Field field, coil::foundation::Point window);
    [[nodiscard]] coil::core::Reply pressNode(NodeId id, coil::foundation::Point window,
                                              bool shift);
    void onMove(coil::foundation::Point window);
    void onRelease(coil::platform::WindowId windowId, coil::foundation::Point window);
    void onScroll(const coil::core::Scroll& scroll);
    [[nodiscard]] coil::core::Reply onMenu(const coil::core::OpenContextMenu& request);
    void onDrop(const coil::core::DropFiles& drop) const;

    [[nodiscard]] const TextCache& texts() const;
    void paintText(coil::render::Painter& painter, std::string_view text,
                   coil::foundation::Rect row, float align, coil::render::Color color) const;
    void paintGrid(coil::render::Painter& painter) const;
    void paintWire(coil::render::Painter& painter, coil::foundation::Point from,
                   coil::foundation::Point to, coil::render::Color color) const;
    void paintWires(coil::render::Painter& painter) const;
    void paintNode(coil::render::Painter& painter, const Node& node) const;
    void paintPorts(coil::render::Painter& painter, const Node& node) const;
    void paintPort(coil::render::Painter& painter, Port port) const;
    void paintFields(coil::render::Painter& painter, const Node& node) const;
    void paintMinimap(coil::render::Painter& painter) const;

    Document* m_document;
    const coil::render::TextShaper* m_shaper;
    coil::render::FontId m_font;
    CanvasRequests m_requests;
    std::function<std::optional<coil::render::SurfaceId>(NodeId)> m_previews;
    std::vector<NodeId> m_selection; ///< Ascending.
    std::variant<std::monostate, Moving, Wiring, Marquee, Panning, Sliding, MinimapDrag> m_gesture;
    coil::foundation::Point m_scroll;
    float m_zoom = 1.0F;
    bool m_showPreviews = true;
    bool m_showMinimap = true;
    bool m_skipMenu = false; ///< A secondary drag just panned: no menu on its release.
    /// Texts by font size in half DIPs, made as zoom levels are used.
    mutable std::map<int, TextCache> m_texts;
};

/// The colour of a node's header, by family.
[[nodiscard]] coil::render::Color headerColor(NodeKind kind) noexcept;

/// A setting as its slider shows it: "0.50", or "8" if whole.
[[nodiscard]] std::string valueText(const ParamSpec& spec, float value);

} // namespace material_editor
