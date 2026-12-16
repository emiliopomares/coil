#include "document.hpp"

#include "image_library.hpp"
#include "material_graph.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

void Document::setOnChanged(std::function<void()> onChanged) {
    m_onChanged = std::move(onChanged);
}

void Document::changed() const {
    if (m_onChanged) {
        m_onChanged();
    }
}

void Document::change(std::string label, const Edit& edit) {
    begin();
    edit(m_graph);
    commit(std::move(label));
}

void Document::begin() {
    if (!m_before) {
        m_before = m_graph;
    }
}

void Document::adjust(const Edit& edit) {
    begin();
    edit(m_graph);
    changed();
}

void Document::commit(std::string label) {
    std::optional<MaterialGraph> before = std::exchange(m_before, std::nullopt);
    if (!before || *before == m_graph) {
        return;
    }
    m_undo.push_back(Step{.label = std::move(label), .graph = std::move(*before)});
    if (m_undo.size() > kMaxUndo) {
        m_undo.erase(m_undo.begin());
    }
    m_redo.clear();
    changed();
}

bool Document::undo() {
    if (m_undo.empty() || m_before) {
        return false;
    }
    Step step = std::move(m_undo.back());
    m_undo.pop_back();
    std::swap(step.graph, m_graph);
    m_redo.push_back(std::move(step));
    changed();
    return true;
}

bool Document::redo() {
    if (m_redo.empty() || m_before) {
        return false;
    }
    Step step = std::move(m_redo.back());
    m_redo.pop_back();
    std::swap(step.graph, m_graph);
    m_undo.push_back(std::move(step));
    changed();
    return true;
}

std::optional<std::string_view> Document::undoLabel() const noexcept {
    return m_undo.empty() ? std::nullopt : std::optional<std::string_view>{m_undo.back().label};
}

std::optional<std::string_view> Document::redoLabel() const noexcept {
    return m_redo.empty() ? std::nullopt : std::optional<std::string_view>{m_redo.back().label};
}

void Document::reset(MaterialGraph graph, ImageLibrary library, std::string path) {
    m_graph = std::move(graph);
    m_library = std::move(library);
    m_saved = m_graph;
    m_path = std::move(path);
    m_before.reset();
    m_undo.clear();
    m_redo.clear();
    changed();
}

void Document::markSaved(std::string path) {
    m_path = std::move(path);
    m_saved = m_graph;
}

} // namespace material_editor
