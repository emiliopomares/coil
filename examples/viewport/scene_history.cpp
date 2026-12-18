#include "scene_history.hpp"

#include "scene_outline.hpp"

#include <coil/core/undo_history.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace viewport_demo {

void SceneHistory::change(std::string label, const std::function<void()>& edit,
                          std::string mergeKey) {
    std::vector<SceneObject> before = *m_scene;
    edit();
    if (*m_scene == before) {
        return;
    }
    const auto restore = [this](const std::vector<SceneObject>& to) {
        *m_scene = to;
        if (m_onRestored) {
            m_onRestored();
        }
    };
    m_history.record(
        coil::core::UndoStep{.label = std::move(label),
                             .undo = [restore, before = std::move(before)] { restore(before); },
                             .redo = [restore, after = *m_scene] { restore(after); },
                             .mergeKey = std::move(mergeKey)});
}

} // namespace viewport_demo
