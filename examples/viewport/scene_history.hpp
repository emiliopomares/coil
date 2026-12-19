#pragma once

#include "scene_outline.hpp"

#include <coil/core/undo_history.hpp>

#include <functional>
#include <string>
#include <vector>

namespace viewport_demo {

/// The undo history of the demo scene. Each change goes through change() and becomes one step that
/// puts the whole scene back as it was (the scene is small), after which onRestored shows it again
/// everywhere. Borrows the scene, which must outlive it. Stays where it is made. UI thread only.
class SceneHistory {
public:
    explicit SceneHistory(std::vector<SceneObject>& scene)
        : m_scene{&scene} {}

    /// Called after undo or redo has changed the scene: the place to show it again.
    void setOnRestored(std::function<void()> onRestored) { m_onRestored = std::move(onRestored); }

    /// Runs `edit`, which changes the scene, and records what it did as a step named `label`,
    /// unless the scene is as it was. Steps with the same non-empty `mergeKey` join
    /// (UndoStep::mergeKey), e.g. the moves of one object while its position is dragged.
    void change(std::string label, const std::function<void()>& edit, std::string mergeKey = {});

    /// Records what changed since the scene was `before` as a step named `label`, unless nothing
    /// did: e.g. at the end of a drag that changed the scene as it went.
    void recordSince(std::string label, std::vector<SceneObject> before, std::string mergeKey = {});

    [[nodiscard]] coil::core::UndoHistory& history() noexcept { return m_history; }

private:
    std::vector<SceneObject>* m_scene;
    coil::core::UndoHistory m_history;
    std::function<void()> m_onRestored;
};

} // namespace viewport_demo
