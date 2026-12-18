// UndoHistory: steps taken back and made again, groups, merging, the saved point and the limit.
#include <coil/core/undo_history.hpp>

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using coil::core::snapshotStep;
using coil::core::UndoHistory;
using coil::core::UndoStep;

/// Sets `value` to `to` and records it, named `label`, with `key` to merge by.
void set(UndoHistory& history, int& value, int to, std::string_view label = "Set",
         std::string_view key = {}) {
    const int before = value;
    value = to;
    history.record(snapshotStep(label, value, before, key));
}

TEST(UndoHistory, TakesStepsBackAndMakesThemAgain) {
    UndoHistory history;
    int value = 0;
    EXPECT_FALSE(history.canUndo());
    EXPECT_FALSE(history.undo());
    set(history, value, 1, "One");
    set(history, value, 2, "Two");
    EXPECT_EQ(history.undoLabel(), std::optional<std::string_view>{"Two"});
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(value, 1);
    EXPECT_EQ(history.redoLabel(), std::optional<std::string_view>{"Two"});
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(history.canUndo());
    ASSERT_TRUE(history.redo());
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(value, 2);
    EXPECT_FALSE(history.redo());
}

TEST(UndoHistory, ANewStepForgetsWhatRedoCouldMakeAgain) {
    UndoHistory history;
    int value = 0;
    set(history, value, 1);
    ASSERT_TRUE(history.undo());
    set(history, value, 5);
    EXPECT_FALSE(history.canRedo());
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(value, 0);
}

TEST(UndoHistory, PerformMakesTheChangeAndRecordsIt) {
    UndoHistory history;
    std::vector<std::string> done;
    history.perform(UndoStep{.label = "Add",
                             .undo = [&done] { done.emplace_back("undo"); },
                             .redo = [&done] { done.emplace_back("redo"); },
                             .mergeKey = {}});
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(done, (std::vector<std::string>{"redo", "undo"}));
}

TEST(UndoHistory, AGroupIsOneStepUndoneInReverse) {
    UndoHistory history;
    std::vector<std::string> done;
    const auto step = [&done](const std::string& name) {
        return UndoStep{.label = name,
                        .undo = [&done, undone = "undo " + name] { done.push_back(undone); },
                        .redo = [&done, redone = "redo " + name] { done.push_back(redone); },
                        .mergeKey = {}};
    };
    history.beginGroup("Move nodes");
    history.record(step("a"));
    history.beginGroup("ignored");
    history.record(step("b"));
    history.endGroup();
    EXPECT_FALSE(history.canUndo()) << "not while a group is open";
    EXPECT_FALSE(history.undo());
    history.endGroup();
    EXPECT_EQ(history.undoLabels(), std::vector<std::string>{"Move nodes"});
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(done, (std::vector<std::string>{"undo b", "undo a"}));
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(done.back(), "redo b");
    history.beginGroup("Nothing");
    history.endGroup();
    EXPECT_EQ(history.undoLabel(), std::optional<std::string_view>{"Move nodes"})
        << "an empty group adds no step";
}

TEST(UndoHistory, StepsWithTheSameKeyJoinUntilSomethingElseHappens) {
    UndoHistory history;
    int value = 0;
    set(history, value, 1, "Drag", "slider");
    set(history, value, 2, "Drag", "slider");
    set(history, value, 3, "Drag", "slider");
    EXPECT_EQ(history.undoLabels().size(), 1U);
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(value, 0) << "the first step's undo";
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(value, 3) << "the last step's redo";
    set(history, value, 4, "Drag", "slider");
    EXPECT_EQ(history.undoLabels().size(), 2U) << "not across a redo";
    history.markSaved();
    set(history, value, 5, "Drag", "slider");
    EXPECT_EQ(history.undoLabels().size(), 3U) << "not across a save";
    set(history, value, 6, "Type", "field");
    EXPECT_EQ(history.undoLabels().size(), 4U) << "not with another key";
}

TEST(UndoHistory, KnowsWhenItIsBackAtTheSavedPoint) {
    UndoHistory history;
    int value = 0;
    EXPECT_TRUE(history.isAtSavedPoint());
    set(history, value, 1);
    EXPECT_FALSE(history.isAtSavedPoint());
    history.markSaved();
    EXPECT_TRUE(history.isAtSavedPoint());
    ASSERT_TRUE(history.undo());
    EXPECT_FALSE(history.isAtSavedPoint());
    ASSERT_TRUE(history.redo());
    EXPECT_TRUE(history.isAtSavedPoint());
    ASSERT_TRUE(history.undo());
    set(history, value, 7);
    EXPECT_FALSE(history.isAtSavedPoint()) << "the saved state can no longer be reached";
    history.clear();
    EXPECT_TRUE(history.isAtSavedPoint());
    EXPECT_FALSE(history.canUndo());
}

TEST(UndoHistory, WhatUndoAndRedoDoIsNotRecordedAgain) {
    UndoHistory history;
    int value = 0;
    // A change whose undo, as an application's setter would, records again.
    const auto setRecording = [&history, &value](int to) { set(history, value, to); };
    history.record(UndoStep{.label = "Set",
                            .undo = [&setRecording] { setRecording(0); },
                            .redo = [&setRecording] { setRecording(1); },
                            .mergeKey = {}});
    value = 1;
    ASSERT_TRUE(history.undo());
    EXPECT_TRUE(history.canRedo()) << "the setter's recording did not clear the redo";
    EXPECT_EQ(history.undoLabels().size(), 0U);
}

TEST(UndoHistory, KeepsAtMostItsLimitAndTellsOfChanges) {
    UndoHistory history{2};
    int changes = 0;
    history.setOnChanged([&changes] { ++changes; });
    int value = 0;
    set(history, value, 1, "1");
    set(history, value, 2, "2");
    set(history, value, 3, "3");
    EXPECT_EQ(history.undoLabels(), (std::vector<std::string>{"2", "3"}));
    ASSERT_TRUE(history.undo());
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(changes, 5);
}

} // namespace
