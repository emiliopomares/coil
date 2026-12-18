#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::core {

/// One change the user can take back: what it is called ("Move node") and how to take it back and
/// make it again. Both run on the UI thread, from UndoHistory::undo() and redo().
struct UndoStep {
    std::string label;
    std::function<void()> undo;
    std::function<void()> redo;
    /// Not empty: a step recorded right after one with the same key joins it, e.g. each move of a
    /// slider being dragged, or each letter typed into one field. The joined step takes the first
    /// one's undo and the last one's redo.
    std::string mergeKey;
};

/// A step that sets `target` back to `before` and forward to the value it has now, e.g. a whole
/// document or one property. `target` must outlive the history's use of the step.
template <typename T>
[[nodiscard]] UndoStep snapshotStep(std::string_view label, T& target, T before,
                                    std::string_view mergeKey = {}) {
    T after = target;
    return UndoStep{.label = std::string{label},
                    .undo = [&target, before = std::move(before)] { target = before; },
                    .redo = [&target, after = std::move(after)] { target = after; },
                    .mergeKey = std::string{mergeKey}};
}

/// The undo and redo history of an editor or a document: the changes made, in order, each of
/// which can be taken back and made again. Changes are recorded after they are made (record), so
/// that the history follows the application rather than driving it.
///
/// - Groups: the steps recorded between beginGroup() and endGroup() become one step, named by the
///   outermost group, e.g. a drag that moves several things. Groups may nest. A group in which
///   nothing was recorded adds no step. While one is open, undo() and redo() do nothing.
/// - Merging: see UndoStep::mergeKey. A step never joins one made before undo(), redo(),
///   markSaved() or seal(), nor one in a group that has closed.
/// - Recording a step forgets what redo() could have made again.
/// - Steps recorded while a step is being undone or redone are ignored: what undo and redo do is
///   already in the history.
/// - At most `limit` steps are kept; the oldest go first.
/// - The saved point: markSaved() says the application saved what it shows now; isAtSavedPoint()
///   tells whether undo and redo have come back to it.
///
/// UI thread only. Copying is not allowed: the steps hold references to the application's data.
class UndoHistory {
public:
    explicit UndoHistory(std::size_t limit = 200);
    UndoHistory(const UndoHistory&) = delete;
    UndoHistory& operator=(const UndoHistory&) = delete;
    UndoHistory(UndoHistory&&) = delete;
    UndoHistory& operator=(UndoHistory&&) = delete;
    ~UndoHistory() = default;

    /// Adds `step`, whose change has been made. Precondition: its undo and redo are set.
    void record(UndoStep step);

    /// Makes `step`'s change (its redo) and records it.
    void perform(UndoStep step);

    /// Opens a group named `label` (see the class). Pair each with an endGroup().
    void beginGroup(std::string label);
    /// Closes the last group opened. Precondition: a group is open.
    void endGroup();

    /// Takes back the last step; false if there is none, or a group is open.
    bool undo();
    /// Makes again the step undo() took back last; false if there is none, or a group is open.
    bool redo();

    [[nodiscard]] bool canUndo() const noexcept { return !m_undo.empty() && m_groups.empty(); }

    [[nodiscard]] bool canRedo() const noexcept { return !m_redo.empty() && m_groups.empty(); }

    /// The labels of the steps undo() and redo() would take, e.g. for "Undo Move node".
    [[nodiscard]] std::optional<std::string_view> undoLabel() const noexcept;
    [[nodiscard]] std::optional<std::string_view> redoLabel() const noexcept;

    /// The labels of all steps undo() can take, oldest first, e.g. for a history panel.
    [[nodiscard]] std::vector<std::string> undoLabels() const;

    /// Whether a step is being undone or redone now.
    [[nodiscard]] bool isReplaying() const noexcept { return m_replaying; }

    /// Forgets every step, e.g. when another document is opened; the state now is the saved one.
    void clear();

    /// Lets no later step join the last one, e.g. once the user lets go of a slider, so that the
    /// next drag of it is a step of its own.
    void seal() noexcept { m_sealed = true; }

    void markSaved();
    [[nodiscard]] bool isAtSavedPoint() const noexcept;

    /// Called after every change of the history: a step recorded, undone or redone, or clear().
    /// The place to update menus and the window's title.
    void setOnChanged(std::function<void()> onChanged) { m_onChanged = std::move(onChanged); }

private:
    struct Entry {
        UndoStep step;
        std::uint64_t id = 0; ///< Unique in this history; the saved point refers to it.
    };

    struct OpenGroup {
        std::string label;
        std::vector<UndoStep> steps;
    };

    void push(UndoStep step);
    void changed() const;
    /// Whether `step` may join the last step.
    [[nodiscard]] bool joins(const UndoStep& step) const;

    std::size_t m_limit;
    std::vector<Entry> m_undo;
    std::vector<Entry> m_redo;
    std::vector<OpenGroup> m_groups;
    std::uint64_t m_nextId = 1;
    /// The id of the last step at the saved point; 0 for none.
    std::uint64_t m_saved = 0;
    /// The last step may not be joined: undo, redo or a save came since, or it was a group.
    bool m_sealed = true;
    bool m_replaying = false;
    std::function<void()> m_onChanged;
};

} // namespace coil::core
