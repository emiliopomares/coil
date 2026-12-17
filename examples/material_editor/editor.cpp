#include "editor.hpp"

#include "canvas.hpp"
#include "document.hpp"
#include "evaluator.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"
#include "node_layout.hpp"
#include "preview_surfaces.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/notification_layer.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::widgets::MenuItem;
using coil::widgets::NotificationKind;

/// A ZoomIn or ZoomOut command multiplies or divides the zoom by this.
constexpr float kZoomStep = 1.25F;
/// Between the Image nodes made by one drop of several files, in canvas units.
constexpr float kCascade = 32.0F;

/// Whether a node of `kind` has a port for a wire that carries `type` and hangs from an inlet
/// (`fromInlet`) or an outlet.
[[nodiscard]] bool takes(NodeKind kind, ValueType type, bool fromInlet) {
    const NodeSpec spec = nodeSpec(kind);
    return fromInlet ? spec.outlet == type
                     : std::ranges::contains(spec.inlets, type, &InletSpec::type);
}

} // namespace

bool isPng(std::string_view path) {
    constexpr std::string_view kExtension = ".png";
    return path.size() > kExtension.size() &&
           std::ranges::equal(
               path.substr(path.size() - kExtension.size()), kExtension,
               [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

Editor::Editor(Document& document, EditorViews views, coil::render::RenderBackend& renderer,
               ImageLoader loadImage, std::ostream& log)
    : m_document(&document)
    , m_views(views)
    , m_surfaces(renderer)
    , m_loadImage(std::move(loadImage))
    , m_log(&log) {
    m_document->setOnChanged([this] { documentChanged(); });
    m_views.canvas->setPreviews([this](NodeId id) { return m_surfaces.find(id); });
    m_views.canvas->setRequests(CanvasRequests{
        .addNodeMenu = [this](coil::platform::WindowId /*window*/, Point at,
                              std::optional<Port> wire) { openAddMenu(at, wire); },
        .nodeMenu = [this](coil::platform::WindowId /*window*/, Point at) { openNodeMenu(at); },
        .chooseImage =
            [this](NodeId id) {
                if (m_choosePicture) {
                    m_choosePicture(id);
                } else {
                    say("drop a PNG file on the node to show it");
                }
            },
        .dropFiles = [this](const std::vector<std::string>& paths, Point at,
                            std::optional<NodeId> onto) { importImages(paths, at, onto); },
        .viewChanged = [this] { showInfo(); },
        .report = [this](std::string line) { say(std::move(line)); }});
    showInfo();
}

void Editor::say(std::string line) {
    *m_log << line << '\n';
    m_views.status->setMessage(std::move(line));
}

void Editor::announce(NotificationKind kind, const std::string& line) {
    say(line);
    const Expected<void> shown =
        m_views.notifications->notify({.kind = kind, .text = line, .action = {}, .onAction = {}});
    if (!shown) {
        *m_log << "no notification: " << shown.error().message() << '\n';
    }
}

void Editor::showInfo() {
    const std::size_t nodes = m_document->graph().nodes().size();
    const std::size_t selected = m_views.canvas->selection().size();
    m_views.status->setInfo(std::format("{} node{}, {} selected    {:.0f}%", nodes,
                                        nodes == 1 ? "" : "s", selected,
                                        m_views.canvas->zoom() * 100.0F));
}

void Editor::documentChanged() {
    m_views.canvas->documentChanged();
    showInfo();
}

bool Editor::canRun(Command command) const {
    switch (command) {
    case Command::Undo:
        return m_document->undoLabel().has_value();
    case Command::Redo:
        return m_document->redoLabel().has_value();
    case Command::Duplicate:
    case Command::Delete:
        return !m_views.canvas->selection().empty();
    case Command::SelectAll:
    case Command::FrameAll:
        return !m_document->graph().nodes().empty();
    case Command::ActualSize:
        return m_views.canvas->zoom() != 1.0F;
    case Command::ZoomIn:
        return m_views.canvas->zoom() < MaterialCanvas::kMaxZoom;
    case Command::ZoomOut:
        return m_views.canvas->zoom() > MaterialCanvas::kMinZoom;
    case Command::Previews:
    case Command::Minimap:
        break;
    }
    return true;
}

std::optional<NodeId> Editor::nodeToExport() const {
    const auto& selection = m_views.canvas->selection();
    if (selection.size() == 1) {
        return selection.front();
    }
    const std::vector<Node>& nodes = m_document->graph().nodes();
    const auto material = std::ranges::find(nodes, NodeKind::Material, &Node::kind);
    return material != nodes.end() ? std::optional{material->id} : std::nullopt;
}

bool Editor::isOn(Command command) const {
    return (command == Command::Previews && m_views.canvas->showsPreviews()) ||
           (command == Command::Minimap && m_views.canvas->showsMinimap());
}

void Editor::run(Command command) {
    if (!canRun(command)) {
        return;
    }
    MaterialCanvas& canvas = *m_views.canvas;
    switch (command) {
    case Command::Undo: {
        const std::string label{m_document->undoLabel().value_or("")};
        if (m_document->undo()) {
            say(std::format("undone: {}", label));
        }
        break;
    }
    case Command::Redo: {
        const std::string label{m_document->redoLabel().value_or("")};
        if (m_document->redo()) {
            say(std::format("redone: {}", label));
        }
        break;
    }
    case Command::Duplicate:
        canvas.duplicateSelection();
        break;
    case Command::Delete:
        canvas.deleteSelection();
        break;
    case Command::SelectAll:
        canvas.selectAll();
        break;
    case Command::FrameAll:
        canvas.frameAll();
        break;
    case Command::ActualSize:
        canvas.setZoom(1.0F);
        break;
    case Command::ZoomIn:
        canvas.setZoom(canvas.zoom() * kZoomStep);
        break;
    case Command::ZoomOut:
        canvas.setZoom(canvas.zoom() / kZoomStep);
        break;
    case Command::Previews:
        canvas.setShowsPreviews(!canvas.showsPreviews());
        break;
    case Command::Minimap:
        canvas.setShowsMinimap(!canvas.showsMinimap());
        break;
    }
}

void Editor::openMenu(Point at, std::vector<MenuItem> items) {
    if (Expected<void> opened = m_views.menu->open(at, std::move(items)); !opened) {
        say(std::format("cannot open the menu: {}", opened.error()));
    }
}

void Editor::openAddMenu(Point at, std::optional<Port> wire) {
    std::optional<ValueType> type;
    const bool fromInlet = wire && wire->inlet;
    if (wire) {
        const Node* const node = m_document->graph().find(wire->node);
        if (node == nullptr) {
            return;
        }
        const NodeSpec spec = nodeSpec(node->kind);
        type = wire->inlet ? std::optional{std::next(spec.inlets.begin(),
                                                     static_cast<std::ptrdiff_t>(*wire->inlet))
                                               ->type}
                           : spec.outlet;
    }
    const Point place = m_views.canvas->view().toCanvas(at);
    std::vector<MenuItem> items;
    std::optional<NodeFamily> family;
    for (const NodeKind kind : kNodeKinds) {
        if (type && !takes(kind, *type, fromInlet)) {
            continue;
        }
        items.push_back(MenuItem{
            .label = std::string{nodeSpec(kind).title},
            .onChoose = [this, kind, place, wire] { m_views.canvas->addNode(kind, place, wire); },
            .separatorAbove = family.has_value() && *family != familyOf(kind)});
        family = familyOf(kind);
    }
    openMenu(at, std::move(items));
}

void Editor::openNodeMenu(Point at) {
    openMenu(at, {MenuItem{.label = "Duplicate", .onChoose = [this] { run(Command::Duplicate); }},
                  MenuItem{.label = "Delete",
                           .onChoose = [this] { run(Command::Delete); },
                           .separatorAbove = true}});
}

void Editor::setChoosePicture(std::function<void(NodeId)> choose) {
    m_choosePicture = std::move(choose);
}

Expected<coil::Image> Editor::readPicture(const std::string& path) const {
    if (!isPng(path)) {
        return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::InvalidArgument,
                                                "not a PNG picture");
    }
    return m_loadImage(path);
}

std::optional<ImageId> Editor::loadPicture(const std::string& path) {
    const std::string name{fileNameOf(path)};
    if (!isPng(path)) {
        announce(NotificationKind::Error, std::format("not loaded: {} is not a PNG picture", name));
        return std::nullopt;
    }
    const Expected<coil::Image> image = readPicture(path);
    if (!image) {
        announce(NotificationKind::Error, std::format("not loaded: {}: {}", name, image.error()));
        return std::nullopt;
    }
    say(std::format("loaded: {} ({} x {})", name, image->width(), image->height()));
    return m_document->library().add(path, *image);
}

void Editor::importImages(const std::vector<std::string>& paths, Point at,
                          std::optional<NodeId> onto) {
    std::vector<ImageId> images;
    for (const std::string& path : paths) {
        if (const std::optional<ImageId> image = loadPicture(path)) {
            images.push_back(*image);
        }
    }
    if (images.empty()) {
        return;
    }
    const coil::foundation::Size size = nodeSize(NodeKind::Image, m_views.canvas->showsPreviews());
    std::vector<NodeId> added;
    m_document->change(images.size() == 1 ? "Load picture" : "Load pictures",
                       [&](MaterialGraph& edited) {
                           auto next = images.begin();
                           if (onto && edited.setImage(*onto, *next)) {
                               ++next;
                           }
                           Point place{.x = std::round(at.x - (size.width / 2.0F)),
                                       .y = std::round(at.y - (size.height / 2.0F))};
                           for (; next != images.end(); ++next) {
                               added.push_back(edited.add(NodeKind::Image, place));
                               edited.setImage(added.back(), *next);
                               place.x += kCascade;
                               place.y += kCascade;
                           }
                       });
    if (!added.empty()) {
        m_views.canvas->select(std::move(added));
    }
}

Expected<void> Editor::prepareFrame(float scale) {
    m_evaluator.update(m_document->graph(), m_document->library());
    const MaterialCanvas& canvas = *m_views.canvas;
    if (!canvas.showsPreviews()) {
        return {};
    }
    const auto side = static_cast<std::uint32_t>(std::lround(kPreviewSide * canvas.zoom() * scale));
    return m_surfaces.update(m_evaluator, canvas.visibleNodes(), side);
}

Expected<void> Editor::release() {
    return m_surfaces.release();
}

} // namespace material_editor
