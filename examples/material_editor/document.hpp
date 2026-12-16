#pragma once

#include "image_library.hpp"
#include "material_graph.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// The material being edited, with its pictures and its undo history. Every change goes through
/// change(), or through begin(), any number of adjust()s and commit() for a drag; each makes one
/// undo step. UI thread only.
class Document {
public:
    /// How many steps undo() can go back.
    static constexpr std::size_t kMaxUndo = 200;

    using Edit = std::function<void(MaterialGraph&)>;

    [[nodiscard]] const MaterialGraph& graph() const noexcept { return m_graph; }

    [[nodiscard]] const ImageLibrary& library() const noexcept { return m_library; }

    /// For adding pictures (which is not an undo step: unused pictures do no harm).
    [[nodiscard]] ImageLibrary& library() noexcept { return m_library; }

    /// Called after every change of the graph, including undo, redo and reset.
    void setOnChanged(std::function<void()> onChanged);

    /// Applies `edit` as one undo step named `label` ("Add node"). No step if nothing changed.
    void change(std::string label, const Edit& edit);

    /// Starts a drag: the changes up to commit() become one step. Commits nothing if one is open.
    void begin();
    /// Changes the graph during a drag (begun now if none is open).
    void adjust(const Edit& edit);
    /// Ends the drag as a step named `label`, or as none if the graph is as it was at begin().
    void commit(std::string label);

    /// Go one step back or forward; false if there is none (or a drag is open).
    bool undo();
    bool redo();

    /// The names of the steps undo() and redo() would take.
    [[nodiscard]] std::optional<std::string_view> undoLabel() const noexcept;
    [[nodiscard]] std::optional<std::string_view> redoLabel() const noexcept;

    /// Replaces everything with `graph` and `library`, with no history, as saved at `path` (empty:
    /// never saved).
    void reset(MaterialGraph graph, ImageLibrary library, std::string path);

    /// The file it was last saved to or opened from; empty if none.
    [[nodiscard]] const std::string& path() const noexcept { return m_path; }

    /// The graph is now in the file `path`.
    void markSaved(std::string path);

    /// Whether the graph differs from the saved one.
    [[nodiscard]] bool isModified() const { return m_graph != m_saved; }

private:
    struct Step {
        std::string label;
        MaterialGraph graph; ///< The other side of the step: before it (undo) or after it (redo).
    };

    void changed() const;

    MaterialGraph m_graph;
    ImageLibrary m_library;
    MaterialGraph m_saved;
    std::string m_path;
    std::optional<MaterialGraph> m_before; ///< The graph at begin(), during a drag.
    std::vector<Step> m_undo;
    std::vector<Step> m_redo;
    std::function<void()> m_onChanged;
};

} // namespace material_editor
