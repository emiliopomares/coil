#include <coil/foundation/value.hpp>

#include <string_view>

namespace coil::foundation {

const Value& Value::at(std::string_view name) const noexcept {
    static const Value kNull;
    const Map* const map = as<Map>();
    if (map == nullptr) {
        return kNull;
    }
    const auto found = map->find(name);
    return found != map->end() ? found->second : kNull;
}

bool operator==(const Value& a, const Value& b) {
    return a.m_data == b.m_data;
}

} // namespace coil::foundation
