#include "document.hpp"

#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/core/undo_history.hpp>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

Document::Document() {
    m_history.setOnChanged([this] { changed(); });
}

void Document::setOnChanged(std::function<void()> onChanged) {
    m_onChanged = std::move(onChanged);
}

void Document::changed() const {
    if (m_onChanged) {
        m_onChanged();
    }
}

void Document::change(std::string_view label, const Edit& edit) {
    begin();
    edit(m_graph);
    commit(label);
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

void Document::commit(std::string_view label) {
    std::optional<MaterialGraph> before = std::exchange(m_before, std::nullopt);
    if (!before || *before == m_graph) {
        return;
    }
    m_history.record(coil::core::snapshotStep(label, m_graph, std::move(*before)));
}

bool Document::undo() {
    return !m_before && m_history.undo();
}

bool Document::redo() {
    return !m_before && m_history.redo();
}

std::optional<std::string_view> Document::undoLabel() const noexcept {
    return m_history.undoLabel();
}

std::optional<std::string_view> Document::redoLabel() const noexcept {
    return m_history.redoLabel();
}

void Document::reset(MaterialGraph graph, ImageLibrary library, std::string path) {
    m_graph = std::move(graph);
    m_library = std::move(library);
    m_saved = m_graph;
    m_path = std::move(path);
    m_before.reset();
    m_history.clear();
}

void Document::markSaved(std::string path) {
    m_path = std::move(path);
    m_saved = m_graph;
    m_history.markSaved();
}

} // namespace material_editor
