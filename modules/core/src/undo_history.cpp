#include <coil/core/undo_history.hpp>
#include <coil/foundation/assert.hpp>

#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::core {

namespace {

/// One step that undoes `steps` last to first and redoes them first to last.
UndoStep combined(std::string label, std::vector<UndoStep> steps) {
    if (steps.size() == 1) {
        UndoStep only = std::move(steps.front());
        only.label = std::move(label);
        only.mergeKey.clear();
        return only;
    }
    const auto shared = std::make_shared<std::vector<UndoStep>>(std::move(steps));
    return UndoStep{.label = std::move(label),
                    .undo =
                        [shared] {
                            for (const UndoStep& step : std::views::reverse(*shared)) {
                                step.undo();
                            }
                        },
                    .redo =
                        [shared] {
                            for (const UndoStep& step : *shared) {
                                step.redo();
                            }
                        },
                    .mergeKey = {}};
}

/// Clears `flag` when it goes out of scope.
class Replaying {
public:
    explicit Replaying(bool& flag)
        : m_flag{&flag} {
        flag = true;
    }

    Replaying(const Replaying&) = delete;
    Replaying& operator=(const Replaying&) = delete;
    Replaying(Replaying&&) = delete;
    Replaying& operator=(Replaying&&) = delete;

    ~Replaying() { *m_flag = false; }

private:
    bool* m_flag;
};

} // namespace

UndoHistory::UndoHistory(std::size_t limit)
    : m_limit{limit} {
    COIL_EXPECTS(limit > 0);
}

void UndoHistory::record(UndoStep step) {
    COIL_EXPECTS(step.undo && step.redo);
    if (m_replaying) {
        return;
    }
    if (!m_groups.empty()) {
        m_groups.back().steps.push_back(std::move(step));
        return;
    }
    push(std::move(step));
}

void UndoHistory::perform(UndoStep step) {
    COIL_EXPECTS(step.undo && step.redo);
    step.redo();
    record(std::move(step));
}

void UndoHistory::beginGroup(std::string label) {
    m_groups.push_back(OpenGroup{.label = std::move(label), .steps = {}});
}

void UndoHistory::endGroup() {
    COIL_EXPECTS(!m_groups.empty());
    OpenGroup group = std::move(m_groups.back());
    m_groups.pop_back();
    if (group.steps.empty()) {
        return;
    }
    if (!m_groups.empty()) {
        // Into the enclosing group, which names the step.
        auto& outer = m_groups.back().steps;
        outer.insert(outer.end(), std::make_move_iterator(group.steps.begin()),
                     std::make_move_iterator(group.steps.end()));
        return;
    }
    push(combined(std::move(group.label), std::move(group.steps)));
    m_sealed = true;
}

bool UndoHistory::joins(const UndoStep& step) const {
    return !m_sealed && !step.mergeKey.empty() && !m_undo.empty() &&
           m_undo.back().step.mergeKey == step.mergeKey;
}

void UndoHistory::push(UndoStep step) {
    m_redo.clear();
    if (joins(step)) {
        m_undo.back().step.redo = std::move(step.redo);
        changed();
        return;
    }
    m_undo.push_back(Entry{.step = std::move(step), .id = m_nextId++});
    if (m_undo.size() > m_limit) {
        m_undo.erase(m_undo.begin());
    }
    m_sealed = false;
    changed();
}

bool UndoHistory::undo() {
    if (!canUndo()) {
        return false;
    }
    Entry entry = std::move(m_undo.back());
    m_undo.pop_back();
    {
        const Replaying replaying{m_replaying};
        entry.step.undo();
    }
    m_redo.push_back(std::move(entry));
    m_sealed = true;
    changed();
    return true;
}

bool UndoHistory::redo() {
    if (!canRedo()) {
        return false;
    }
    Entry entry = std::move(m_redo.back());
    m_redo.pop_back();
    {
        const Replaying replaying{m_replaying};
        entry.step.redo();
    }
    m_undo.push_back(std::move(entry));
    m_sealed = true;
    changed();
    return true;
}

std::optional<std::string_view> UndoHistory::undoLabel() const noexcept {
    if (m_undo.empty()) {
        return std::nullopt;
    }
    return std::string_view{m_undo.back().step.label};
}

std::optional<std::string_view> UndoHistory::redoLabel() const noexcept {
    if (m_redo.empty()) {
        return std::nullopt;
    }
    return std::string_view{m_redo.back().step.label};
}

std::vector<std::string> UndoHistory::undoLabels() const {
    std::vector<std::string> labels;
    labels.reserve(m_undo.size());
    for (const Entry& entry : m_undo) {
        labels.push_back(entry.step.label);
    }
    return labels;
}

void UndoHistory::clear() {
    m_undo.clear();
    m_redo.clear();
    m_groups.clear();
    m_saved = 0;
    m_sealed = true;
    changed();
}

void UndoHistory::markSaved() {
    m_saved = m_undo.empty() ? 0 : m_undo.back().id;
    m_sealed = true;
}

bool UndoHistory::isAtSavedPoint() const noexcept {
    return (m_undo.empty() ? 0 : m_undo.back().id) == m_saved;
}

void UndoHistory::changed() const {
    if (m_onChanged) {
        m_onChanged();
    }
}

} // namespace coil::core
