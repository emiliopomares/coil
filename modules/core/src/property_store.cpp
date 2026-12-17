#include <coil/core/property_store.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/value.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::core {

struct PropertyStore::Bindings {
    struct Bound {
        std::string path;
        /// Shared, so that it lasts while it runs even if it ends its own binding.
        std::shared_ptr<const Show> show;
    };

    std::map<std::uint64_t, Bound> byId; ///< In the order they were made.
    std::uint64_t nextId = 1;
};

PropertyStore::Binding::Binding(const std::shared_ptr<Bindings>& bindings, std::uint64_t id)
    : m_bindings{bindings}
    , m_id{id} {}

PropertyStore::Binding::Binding(Binding&& other) noexcept
    : m_bindings{std::exchange(other.m_bindings, {})}
    , m_id{other.m_id} {}

PropertyStore::Binding& PropertyStore::Binding::operator=(Binding&& other) noexcept {
    if (this != &other) {
        release();
        m_bindings = std::exchange(other.m_bindings, {});
        m_id = other.m_id;
    }
    return *this;
}

PropertyStore::Binding::~Binding() {
    release();
}

void PropertyStore::Binding::release() noexcept {
    if (const std::shared_ptr<Bindings> bindings = m_bindings.lock()) {
        bindings->byId.erase(m_id);
    }
    m_bindings.reset();
}

PropertyStore::PropertyStore()
    : m_bindings{std::make_shared<Bindings>()} {}

PropertyStore::~PropertyStore() = default;

foundation::Value PropertyStore::get(std::string_view path) const {
    const auto found = m_values.find(path);
    return found != m_values.end() ? found->second : foundation::Value{};
}

void PropertyStore::set(std::string_view path, const foundation::Value& value) {
    if (get(path) == value) {
        return;
    }
    if (value.isNull()) {
        m_values.erase(m_values.find(path));
    } else {
        m_values.insert_or_assign(std::string{path}, value);
    }
    std::vector<std::uint64_t> ids;
    for (const auto& [id, bound] : m_bindings->byId) {
        if (bound.path == path) {
            ids.push_back(id);
        }
    }
    // Any of them may end bindings, and set values.
    for (const std::uint64_t id : ids) {
        const auto found = m_bindings->byId.find(id);
        if (found != m_bindings->byId.end()) {
            const std::shared_ptr<const Show> show = found->second.show;
            (*show)(get(path));
        }
    }
}

PropertyStore::Binding PropertyStore::bind(std::string path, Show show) {
    COIL_EXPECTS(show != nullptr);
    const auto shared = std::make_shared<const Show>(std::move(show));
    const std::uint64_t id = m_bindings->nextId++;
    const foundation::Value value = get(path);
    m_bindings->byId.emplace(id, Bindings::Bound{.path = std::move(path), .show = shared});
    Binding binding{m_bindings, id};
    (*shared)(value);
    return binding;
}

} // namespace coil::core
