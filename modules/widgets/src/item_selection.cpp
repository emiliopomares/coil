#include <coil/foundation/assert.hpp>
#include <coil/widgets/item_selection.hpp>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace coil::widgets {

bool ItemSelection::contains(ItemId id) const {
    return std::ranges::binary_search(m_ids, id);
}

bool ItemSelection::replace(std::vector<ItemId> ids) {
    std::ranges::sort(ids);
    const auto repeats = std::ranges::unique(ids);
    ids.erase(repeats.begin(), repeats.end());
    if (ids == m_ids) {
        return false;
    }
    m_ids = std::move(ids);
    return true;
}

bool ItemSelection::assign(std::vector<ItemId> ids) {
    if (m_mode == SelectionMode::None) {
        ids.clear();
    } else if (m_mode == SelectionMode::Single && ids.size() > 1) {
        ids.resize(1);
    }
    m_current = ids.empty() ? std::nullopt : std::optional{ids.back()};
    m_anchor = m_current;
    return replace(std::move(ids));
}

bool ItemSelection::toggle(ItemId id) {
    if (m_mode != SelectionMode::Multiple) {
        return assign({id});
    }
    m_current = id;
    m_anchor = id;
    const auto at = std::ranges::lower_bound(m_ids, id);
    if (at != m_ids.end() && *at == id) {
        m_ids.erase(at);
    } else {
        m_ids.insert(at, id);
    }
    return true;
}

bool ItemSelection::extend(std::vector<ItemId> range, ItemId current) {
    COIL_EXPECTS(m_mode == SelectionMode::Multiple);
    m_current = current;
    if (!m_anchor) {
        m_anchor = current;
    }
    return replace(std::move(range));
}

bool ItemSelection::clear() {
    return assign({});
}

bool ItemSelection::prune(const std::function<bool(ItemId)>& exists) {
    const auto keep = [&exists](std::optional<ItemId> id) {
        return id && exists(*id) ? id : std::nullopt;
    };
    m_current = keep(m_current);
    m_anchor = keep(m_anchor);
    return std::erase_if(m_ids, [&exists](ItemId id) { return !exists(id); }) > 0;
}

} // namespace coil::widgets
