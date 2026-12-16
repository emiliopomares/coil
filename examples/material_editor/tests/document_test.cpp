// The document: one undo step per change or drag, and whether it differs from the saved file.
#include "document.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <optional>

namespace {

using material_editor::Document;
using material_editor::ImageLibrary;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;

void addColor(Document& document) {
    document.change("Add node",
                    [](MaterialGraph& graph) { graph.add(NodeKind::Color, {.x = 0, .y = 0}); });
}

std::size_t nodeCount(const Document& document) {
    return document.graph().nodes().size();
}

TEST(Document, UndoAndRedoWalkThroughTheChangesByName) {
    Document document;
    EXPECT_FALSE(document.undo());
    EXPECT_EQ(document.undoLabel(), std::nullopt);
    addColor(document);
    document.change("Move node", [](MaterialGraph& graph) { graph.move(1, {.x = 9, .y = 9}); });
    EXPECT_EQ(document.undoLabel(), "Move node");
    EXPECT_TRUE(document.undo());
    EXPECT_EQ(document.graph().nodes().front().position.x, 0.0F);
    EXPECT_EQ(document.undoLabel(), "Add node");
    EXPECT_EQ(document.redoLabel(), "Move node");
    EXPECT_TRUE(document.undo());
    EXPECT_EQ(nodeCount(document), 0U);
    EXPECT_TRUE(document.redo());
    EXPECT_TRUE(document.redo());
    EXPECT_FALSE(document.redo());
    EXPECT_EQ(document.graph().nodes().front().position.x, 9.0F);
    EXPECT_TRUE(document.undo());
    addColor(document);
    EXPECT_EQ(document.redoLabel(), std::nullopt) << "a new change drops what was undone";
}

TEST(Document, ADragIsOneStepAndOneThatChangesNothingIsNone) {
    Document document;
    addColor(document);
    int changes = 0;
    document.setOnChanged([&changes] { ++changes; });
    document.begin();
    for (const float x : {1.0F, 2.0F, 3.0F}) {
        document.adjust([x](MaterialGraph& graph) { graph.move(1, {.x = x, .y = 0}); });
    }
    EXPECT_EQ(changes, 3) << "seen live";
    EXPECT_FALSE(document.undo()) << "not in the middle of a drag";
    document.commit("Move node");
    EXPECT_TRUE(document.undo());
    EXPECT_EQ(document.graph().nodes().front().position.x, 0.0F);

    document.begin();
    document.commit("Move node");
    document.change("Nothing", [](MaterialGraph& /*graph*/) {});
    EXPECT_EQ(document.undoLabel(), "Add node");
    EXPECT_EQ(document.redoLabel(), "Move node") << "doing nothing keeps the redo steps";
}

TEST(Document, ItIsModifiedWhileItDiffersFromTheSavedGraph) {
    Document document;
    EXPECT_FALSE(document.isModified());
    addColor(document);
    EXPECT_TRUE(document.isModified());
    document.markSaved("/a.coilmat");
    EXPECT_FALSE(document.isModified());
    EXPECT_EQ(document.path(), "/a.coilmat");
    EXPECT_TRUE(document.undo());
    EXPECT_TRUE(document.isModified());
    EXPECT_TRUE(document.redo());
    EXPECT_FALSE(document.isModified()) << "back to what was saved";
}

TEST(Document, ResetStartsAfreshAndOldStepsAreEventuallyForgotten) {
    Document document;
    for (std::size_t i = 0; i < Document::kMaxUndo + 5; ++i) {
        addColor(document);
    }
    std::size_t undone = 0;
    while (document.undo()) {
        ++undone;
    }
    EXPECT_EQ(undone, Document::kMaxUndo);
    EXPECT_EQ(nodeCount(document), 5U);
    MaterialGraph other;
    other.add(NodeKind::Noise, {});
    document.reset(other, ImageLibrary{}, "/b.coilmat");
    EXPECT_EQ(document.graph(), other);
    EXPECT_FALSE(document.undo() || document.redo() || document.isModified());
}

} // namespace
