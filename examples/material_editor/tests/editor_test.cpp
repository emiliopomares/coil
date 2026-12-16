// The controller: commands, when they can run, and where loaded pictures go.
#include "canvas.hpp"
#include "document.hpp"
#include "editor.hpp"
#include "material_graph.hpp"
#include "shell.hpp"
#include "theme.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/testing/recording_render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/widgets/context_menu.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

using material_editor::Command;
using material_editor::Document;
using material_editor::Editor;
using material_editor::MaterialCanvas;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;
using material_editor::Port;

/// An editor over an empty document, with a 1000 x 800 canvas.
struct Harness {
    Harness() {
        EXPECT_TRUE(
            coil::layout::layoutRoot(canvas, {.width = 1000.0F, .height = 800.0F}).has_value());
    }

    NodeId add(NodeKind kind) {
        NodeId id = 0;
        document.change("Add node", [&](MaterialGraph& graph) { id = graph.add(kind, {}); });
        return id;
    }

    /// The labels of the open menu.
    [[nodiscard]] std::vector<std::string> offered() const {
        std::vector<std::string> labels;
        for (std::size_t i = 0; menu->isOpen() && i < menu->itemCount(); ++i) {
            labels.push_back(menu->item(i).label);
        }
        return labels;
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::render::testing::RecordingRenderBackend renderer;
    coil::render::FontId font = engine.addFont({});
    material_editor::TextCache text{engine, font, 12.0F};
    Document document;
    MaterialCanvas canvas{context, document, engine, font};
    material_editor::StatusBar status{context, text};
    std::unique_ptr<coil::widgets::ContextMenu> menu =
        coil::widgets::ContextMenu::create(context, engine, {.text = {.font = font}});
    std::ostringstream log;
    Editor editor{document,
                  {.canvas = &canvas, .status = &status, .menu = menu.get()},
                  renderer,
                  [](const std::string&) -> coil::foundation::Expected<coil::Image> {
                      return coil::Image{4, 2};
                  },
                  log};
};

TEST(Editor, UndoAndRedoWalkTheSteps) {
    Harness h;
    EXPECT_FALSE(h.editor.canRun(Command::Undo));
    h.add(NodeKind::Color);
    h.editor.run(Command::Undo);
    EXPECT_TRUE(h.document.graph().nodes().empty());
    EXPECT_FALSE(h.editor.canRun(Command::Undo));
    EXPECT_TRUE(h.editor.canRun(Command::Redo));
    h.editor.run(Command::Redo);
    EXPECT_EQ(h.document.graph().nodes().size(), 1U);
    EXPECT_FALSE(h.editor.canRun(Command::Redo));
    EXPECT_EQ(h.log.str(), "undone: Add node\nredone: Add node\n");
}

TEST(Editor, SelectionCommandsNeedASelection) {
    Harness h;
    h.add(NodeKind::Color);
    h.add(NodeKind::Noise);
    EXPECT_FALSE(h.editor.canRun(Command::Delete));
    EXPECT_FALSE(h.editor.canRun(Command::Duplicate));
    h.editor.run(Command::SelectAll);
    EXPECT_EQ(h.canvas.selection().size(), 2U);
    h.editor.run(Command::Duplicate);
    EXPECT_EQ(h.document.graph().nodes().size(), 4U);
    h.editor.run(Command::Delete);
    EXPECT_EQ(h.document.graph().nodes().size(), 2U);
}

TEST(Editor, ZoomCommandsStopAtTheLimits) {
    Harness h;
    EXPECT_FALSE(h.editor.canRun(Command::ActualSize));
    h.editor.run(Command::ZoomIn);
    EXPECT_FLOAT_EQ(h.canvas.zoom(), 1.25F);
    h.editor.run(Command::ActualSize);
    EXPECT_EQ(h.canvas.zoom(), 1.0F);
    h.editor.run(Command::ZoomOut);
    EXPECT_FLOAT_EQ(h.canvas.zoom(), 0.8F);
    h.canvas.setZoom(MaterialCanvas::kMaxZoom);
    EXPECT_FALSE(h.editor.canRun(Command::ZoomIn));
    h.canvas.setZoom(MaterialCanvas::kMinZoom);
    EXPECT_FALSE(h.editor.canRun(Command::ZoomOut));
}

TEST(Editor, PreviewsAndMinimapSwitchOnAndOff) {
    Harness h;
    for (const Command command : {Command::Previews, Command::Minimap}) {
        EXPECT_TRUE(h.editor.isOn(command));
        h.editor.run(command);
        EXPECT_FALSE(h.editor.isOn(command));
        h.editor.run(command);
        EXPECT_TRUE(h.editor.isOn(command));
    }
}

TEST(Editor, AWireIsOnlyOfferedNodesThatCanTakeIt) {
    Harness h;
    h.editor.openAddMenu({}, std::nullopt);
    EXPECT_EQ(h.offered().size(), 15U) << "every kind";
    const NodeId image = h.add(NodeKind::Image);
    h.editor.openAddMenu({}, Port{.node = image, .inlet = 0});
    EXPECT_EQ(h.offered(),
              (std::vector<std::string>{"Coordinates", "Tile & offset", "Rotate", "Warp"}))
        << "its UV inlet takes what makes UVs";
}

TEST(Editor, TheFirstPictureGoesIntoTheNodeItWasDroppedOn) {
    Harness h;
    const NodeId image = h.add(NodeKind::Image);
    h.editor.importImages({"/a.png", "/b.png"}, {}, image);
    const auto& nodes = h.document.graph().nodes();
    ASSERT_EQ(nodes.size(), 2U);
    EXPECT_EQ(nodes.front().id, image);
    EXPECT_NE(nodes.front().image, 0U);
    EXPECT_NE(nodes.back().image, 0U);
    EXPECT_NE(nodes.back().image, nodes.front().image);
    EXPECT_EQ(h.document.undoLabel(), "Load pictures");
}

} // namespace
